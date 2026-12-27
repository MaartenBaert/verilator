// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend: bind names, operators and literals to declarations
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
//
// A pass over the syntax tree of each design unit, before anything is elaborated. It walks the
// declarative regions in source order, so what a name can denote is what was declared so far, and
// gives every name, operator, literal, aggregate and call one declaration and one base type:
//
//  - Region and lookup(): visibility (IEEE 1076-2008 12.3, 12.4)
//  - options(): the types an expression can have by itself, from its operands up (12.5)
//  - settle(): the one that the context allows, from the complete expression down
//
// Neither depends on the value of a generic or a bound, so one pass serves all instances. In a
// generic package or entity a generic type is a type of its own. The declarations of a package
// instance are copies with the actual types.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlNativeBind.h"

VL_DEFINE_DEBUG_FUNCTIONS;

namespace vhdlnative {

namespace {

//! One way to read an expression
struct Option final {
    const TypeDef* typep;
    int conversions = 0;  // Implicit conversions of universal operands that it takes
    bool convertible = false;  // A universal operand that can be converted (9.3.6)
    const Declaration* declp = nullptr;
    Expr::Role role = Expr::ROLE_VALUE;
    const TypeDef* prefixp = nullptr;  // Type of the prefix of an indexed name or a slice
};

//! All ways to read an expression by itself
struct Options final {
    // A string literal, an aggregate and `null` have the type that the context gives them
    enum Any : uint8_t { NONE, STRING, COMPOSITE, ACCESS, UNKNOWN } any = NONE;
    std::vector<Option> list;
    static Options unknown() {
        Options out;
        out.any = UNKNOWN;  // Reported already
        return out;
    }
};

//! What a name denotes when it is not a value
struct Denoted final {
    DeclarationList decls;
    Region* regionp = nullptr;  // A package or an enclosing construct, as a prefix
    bool library = false;  // The logical name of a library
};

//! The types of an instance by those of the generic unit
struct TypeMap final {
    std::map<const TypeDef*, const TypeDef*> types;  // Null until it is asked for
    Region* regionp = nullptr;  // Of the instance, which declares the copies
};

bool isOperatorName(const std::string& name) {
    return !std::isalpha(static_cast<unsigned char>(name[0])) && name[0] != '\''
           && name[0] != '\\';
}

std::string foldedName(const std::string& name) {
    return !name.empty() && name[0] == '\\' ? name : VString::downcase(name);
}

class Binder final {
    DesignLibrary& m_library;  // The parsed design
    Declarations& m_all;  // What is made for it
    Region* m_regionp = nullptr;  // The innermost one
    const TypeDef* m_returnp = nullptr;  // Result of the function around a statement
    std::vector<const Expr*> m_alternatives;  // Values of the assignment around a statement
    std::unordered_map<const Expr*, Options> m_options;  // Of the complete expression at hand
    std::unordered_set<std::string> m_reported;  // Messages with their place, each only once
    std::size_t m_bound = 0;  // Expressions with a type
    std::size_t m_unknown = 0;  // Without one, after a message

    struct EntityInfo final {
        EntityUnit* unitp = nullptr;
        Region* regionp = nullptr;
        Declaration* declp = nullptr;
        bool busy = false;
    };
    std::map<std::string, EntityInfo> m_entities;
    struct PackageInfo final {
        PackageUnit* unitp = nullptr;
        PackageInstance* instancep = nullptr;
        Region* regionp = nullptr;
        Declaration* declp = nullptr;
        bool started = false;
    };
    std::map<std::string, PackageInfo> m_packages;
    std::map<const Region*, std::set<const Declaration*>> m_withBody;  // Subprograms with a body
    std::map<std::string, const ContextUnit*> m_contexts;

    const TypeDef* const m_booleanp = m_all.predefinedp("boolean");
    const TypeDef* const m_integerp = m_all.predefinedp("integer");
    const TypeDef* const m_stringp = m_all.predefinedp("string");
    const TypeDef* const m_timep = m_all.predefinedp("time");
    const TypeDef* const m_severityp = m_all.predefinedp("severity_level");
    const TypeDef* const m_universalIntegerp = m_all.universalIntegerp();
    const TypeDef* const m_universalRealp = m_all.universalRealp();

    //==================================================================
    // Messages

    void message(const char* kindp, FileLine* const flp, const std::string& text) {
        const std::string line = (flp ? flp->ascii() : std::string{"?"}) + ": " + text;
        if (!m_reported.insert(line).second) return;
        UINFO(1, "BIND " << kindp << " " << line);
    }
    void error(FileLine* const flp, const std::string& text) { message("error", flp, text); }
    //! For a comparison with the cross references of GHDL
    void traceUse(FileLine* const flp, const Declaration* const declp, const bool infix = false) {
        const Declaration* const targetp = declp->targetp();
        FileLine* const declFlp = (targetp->name == declp->name ? targetp : declp)->flp;
        UINFO(2, "BIND " << (infix ? "operator " : "use ") << flp->ascii() << " " << declp->name
                         << " " << (declFlp ? declFlp->ascii() : "standard"));
    }
    void unsupported(FileLine* const flp, const std::string& text) {
        message("unsupported", flp, text);
    }
    static std::string typeName(const TypeDef* const typep) {
        return typep ? typep->describe() : "unknown type";
    }
    //! The types an operand can have, for a message
    std::string typesOf(const Expr* const exprp) {
        const auto it = m_options.find(exprp);
        if (it == m_options.end()) return "open";
        const Options& options = it->second;
        switch (options.any) {
        case Options::STRING: return "string literal";
        case Options::COMPOSITE: return "aggregate";
        case Options::ACCESS: return "null";
        case Options::UNKNOWN: return "unknown type";
        case Options::NONE: break;
        }
        std::string out;
        std::set<const TypeDef*> seen;
        for (const Option& option : options.list) {
            if (!seen.insert(option.typep).second) continue;
            out += (out.empty() ? "" : " or ") + typeName(option.typep);
        }
        return out;
    }

    //==================================================================
    // Visibility

    class RegionScope final {
        Binder& m_binder;  // Its current region changes
        Region* const m_outerp;  // The region to return to

    public:
        RegionScope(Binder& binder, Region* const regionp)
            : m_binder{binder}
            , m_outerp{binder.m_regionp} {
            m_binder.m_regionp = regionp;
        }
        RegionScope(Binder& binder, const std::string& name)
            : RegionScope{binder, binder.m_all.newRegion(name, binder.m_regionp)} {}
        ~RegionScope() { m_binder.m_regionp = m_outerp; }
        VL_UNCOPYABLE(RegionScope);
    };

    //! The names of a declaration that has begun but not ended
    class Pending final {
        Region* const m_regionp;  // Where the declaration is
        std::vector<std::string> m_names;  // Those hidden until it ends

    public:
        explicit Pending(Region* const regionp)
            : m_regionp{regionp} {}
        void add(const std::string& name) {
            m_names.push_back(name);
            m_regionp->pending[name] = true;
            m_regionp->visible.clear();
        }
        ~Pending() {
            for (const std::string& name : m_names) m_regionp->pending.erase(name);
            m_regionp->visible.clear();
        }
        VL_UNCOPYABLE(Pending);
    };

    //! The declarations of a region under one name, without implicit ones that an explicit one
    //! hides
    static DeclarationList unhidden(const DeclarationList& list) {
        const bool both
            = std::any_of(list.begin(), list.end(), [](const auto* p) { return p->implicit; })
              && std::any_of(list.begin(), list.end(), [](const auto* p) { return !p->implicit; });
        if (!both) return list;
        DeclarationList out;
        for (const Declaration* const declp : list) {
            if (declp->implicit
                && std::any_of(list.begin(), list.end(), [&](const Declaration* const otherp) {
                       return !otherp->implicit && otherp->sameProfile(*declp);
                   })) {
                continue;
            }
            out.push_back(declp);
        }
        return out;
    }

    //! What a simple name can denote where it stands: none, one declaration, or several that are
    //! overloaded
    const DeclarationList& lookup(const std::string& name) { return lookup(m_regionp, name); }
    const DeclarationList& lookup(Region* const regionp, const std::string& name) {
        const auto it = regionp->visible.find(name);
        if (it != regionp->visible.end()) return it->second;
        const bool pending = regionp->pending.count(name);
        if (regionp->parentp && regionp->uses.empty() && !pending
            && regionp->declared(name).empty()) {
            return lookup(regionp->parentp, name);
        }
        DeclarationList out;
        bool complete = false;  // Whatever is declared further out is hidden
        for (Region* scopep = regionp; scopep && !complete; scopep = scopep->parentp) {
            if (scopep->pending.count(name)) break;
            const std::size_t inner = out.size();
            for (const Declaration* const declp : unhidden(scopep->declared(name))) {
                if (!declp->isOverloadable()) {
                    // The full declaration of a constant comes after the deferred one
                    if (!inner) out.assign(1, declp);
                    complete = true;
                    continue;
                }
                const bool hidden = std::any_of(
                    out.begin(), out.begin() + static_cast<std::ptrdiff_t>(inner),
                    [&](const Declaration* const p) { return p->sameProfile(*declp); });
                if (!hidden && !complete) out.push_back(declp);
            }
            if (scopep->pending.count(name)) complete = true;
        }
        for (Region* scopep = regionp; scopep; scopep = scopep->parentp) {
            if (scopep->pending.count(name)) complete = true;
        }
        if (!complete) addUsed(regionp, name, out);
        return regionp->visible[name] = std::move(out);
    }
    //! Add the declarations that use clauses make visible (12.4)
    void addUsed(Region* const regionp, const std::string& name, DeclarationList& out) {
        DeclarationList used;
        const auto add = [&](const Declaration* const declp) {
            // The same thing by two ways is one
            if (std::none_of(used.begin(), used.end(), [&](const Declaration* const p) {
                    return p->targetp() == declp->targetp();
                })) {
                used.push_back(declp);
            }
        };
        const auto addRegion = [&](Region* const packagep) {
            for (const Declaration* const declp : unhidden(packagep->declared(name))) add(declp);
        };
        for (const Region* scopep = regionp; scopep; scopep = scopep->parentp) {
            for (const Region::Use& use : scopep->uses) {
                if (use.unitp) {
                    if (use.name == name) add(use.unitp);
                } else if (use.name.empty() || use.name == name) {
                    addRegion(use.regionp);
                } else if (use.typep && use.typep->regionp) {
                    for (const Declaration* const declp :
                         unhidden(use.typep->regionp->operationsOf(use.typep, name))) {
                        add(declp);
                    }
                }
            }
        }
        addRegion(m_all.standardp("standard"));
        if (used.size() > 1 && std::any_of(used.begin(), used.end(), [](const auto* p) {
                return !p->isOverloadable();
            })) {
            return;  // They hide each other
        }
        const std::size_t direct = out.size();
        for (const Declaration* const declp : unhidden(used)) {
            const bool hidden
                = std::any_of(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(direct),
                              [&](const auto* p) { return p->isHomograph(*declp); });
            if (!hidden) out.push_back(declp);
        }
    }
    //! Why a name denotes nothing
    std::string whyInvisible(const std::string& name) {
        for (const Region* scopep = m_regionp; scopep; scopep = scopep->parentp) {
            if (scopep->pending.count(name)) {
                return "'" + name + "' is not visible within its own declaration";
            }
        }
        std::string packages;
        for (const Region* scopep = m_regionp; scopep; scopep = scopep->parentp) {
            for (const Region::Use& use : scopep->uses) {
                if (use.unitp || (!use.name.empty() && use.name != name)) continue;
                if (use.regionp->declared(name).empty()) continue;
                if (packages.find("'" + use.regionp->name + "'") != std::string::npos) continue;
                packages += (packages.empty() ? "'" : " and '") + use.regionp->name + "'";
            }
        }
        if (!packages.empty()) {
            return "'" + name + "' is not visible, because the packages " + packages
                   + " both declare it";
        }
        return "no declaration of '" + name + "' is visible here";
    }

    //==================================================================
    // Names that are no values: packages, types, subprograms, prefixes

    //! What the name of a package denotes, once for each package
    const Declaration* packageDeclp(Region* const regionp) {
        if (!regionp->packagep) {
            Declaration* const declp = m_all.newDecl(NameClass::PACKAGE, regionp->name);
            declp->regionp = regionp;
            regionp->packagep = declp;
        }
        return regionp->packagep;
    }
    //! The region of a package by its name in a library
    Region* packageRegionp(const std::string& library, const std::string& name) {
        const bool standardFirst = library == "ieee" || library == "std";
        if (standardFirst) {
            if (Region* const regionp = m_all.standardp(name)) return regionp;
        }
        const auto it = m_packages.find(name);
        if (it != m_packages.end()) return declarePackage(it->second);
        return standardFirst ? nullptr : m_all.standardp(name);
    }

    //! The things that a chain of names denotes; none of both if nothing is found
    Denoted denote(const std::vector<std::string>& names) {
        Denoted out;
        for (std::size_t i = 0; i < names.size(); ++i)
            out = i ? select(out, names[i], names[i - 1]) : denoteRoot(names[0]);
        return out;
    }
    Denoted denoteRoot(const std::string& name) {
        Denoted out;
        out.decls = lookup(name);
        if (out.decls.empty()) {
            out.library = true;
        } else if (out.decls.size() == 1) {
            out.regionp = out.decls[0]->regionp;
        }
        return out;
    }
    Denoted select(const Denoted& prefix, const std::string& name, const std::string& prefixName) {
        Denoted out;
        Region* regionp = prefix.regionp;
        if (prefix.library) {
            if (Region* const packagep = packageRegionp(prefixName, name)) {
                out.regionp = packagep;
                out.decls.push_back(packageDeclp(packagep));
                return out;
            }
        }
        if (!regionp) {  // A construct around this place, by its name
            for (Region* scopep = m_regionp; scopep; scopep = scopep->parentp) {
                if (scopep->name == prefixName && !prefixName.empty()) {
                    regionp = scopep;
                    break;
                }
            }
        }
        for (; regionp; regionp = regionp->extendsp) {
            for (const Declaration* const declp : unhidden(regionp->declared(name))) {
                if (std::none_of(out.decls.begin(), out.decls.end(),
                                 [&](const auto* p) { return p->isHomograph(*declp); })) {
                    out.decls.push_back(declp);
                }
            }
        }
        if (out.decls.size() == 1) out.regionp = out.decls[0]->regionp;
        return out;
    }
    //! What an expression denotes if it is a name of a declaration, else nothing
    Denoted denote(const Expr& expr) {
        if (expr.kind == Expr::NAME) return denoteRoot(expr.text);
        if (expr.kind == Expr::SELECTED && expr.a
            && (expr.a->kind == Expr::NAME || expr.a->kind == Expr::SELECTED)) {
            const Denoted prefix = denote(*expr.a);
            // An object, or an element of one, as the prefix of a record element is a value
            const bool value = !prefix.regionp && !prefix.library
                               && (prefix.decls.empty()
                                   || std::any_of(prefix.decls.begin(), prefix.decls.end(),
                                                  [](const auto* p) { return p->isObject(); }));
            if (value) return Denoted{};
            return select(prefix, expr.text, expr.a->text);
        }
        return Denoted{};
    }
    static std::vector<std::string> joined(std::vector<std::string> prefix,
                                           const std::string& name) {
        prefix.push_back(name);
        return prefix;
    }
    static std::string dotted(const std::vector<std::string>& names) {
        std::string out;
        for (const std::string& name : names) out += (out.empty() ? "" : ".") + name;
        return out;
    }

    //! The base type that a type mark denotes, or null after a message
    const TypeDef* typeOfMark(const std::vector<std::string>& names, FileLine* const flp) {
        const Denoted denoted = denote(names);
        if (denoted.decls.empty()) {
            error(flp, names.size() == 1
                           ? whyInvisible(names[0])
                           : "no declaration of '" + dotted(names) + "' is visible here");
            return nullptr;
        }
        const Declaration* const declp = denoted.decls[0];
        traceUse(flp, declp);
        if (declp->cls != NameClass::TYPE) {
            error(flp, "'" + dotted(names) + "' is a " + declp->describe() + ", not a type");
            return nullptr;
        }
        return declp->typep;
    }

    //==================================================================
    // Types that an expression can have by itself

    //! The number of implicit conversions with which an expression has a type, or -1 if it cannot
    static int fits(const Options& options, const TypeDef* const wantp) {
        if (!wantp) return 0;  // Unknown: reported already
        switch (options.any) {
        case Options::UNKNOWN: return 0;
        case Options::STRING: return wantp->isString() ? 0 : -1;
        case Options::COMPOSITE: return wantp->isComposite() ? 0 : -1;
        case Options::ACCESS: return wantp->kind == TypeDef::ACCESS ? 0 : -1;
        case Options::NONE: break;
        }
        int best = -1;
        for (const Option& option : options.list) {
            const int cost = fits(option, wantp);
            if (cost >= 0 && (best < 0 || cost < best)) best = cost;
        }
        return best;
    }
    static int fits(const Option& option, const TypeDef* const wantp) {
        if (!option.typep || option.typep == wantp) return option.conversions;
        const bool converts = option.convertible
                              && ((option.typep->kind == TypeDef::UNIVERSAL_INTEGER
                                   && wantp->kind == TypeDef::INTEGER)
                                  || (option.typep->kind == TypeDef::UNIVERSAL_REAL
                                      && wantp->kind == TypeDef::REAL));
        return converts ? option.conversions + 1 : -1;
    }
    static Options one(const TypeDef* const typep, const Declaration* const declp = nullptr) {
        if (!typep) return Options::unknown();
        Options out;
        Option option{typep};
        option.declp = declp;
        out.list.push_back(option);
        return out;
    }
    static Options universal(const TypeDef* const typep) {
        Options out = one(typep);
        out.list[0].convertible = true;
        return out;
    }

    //! `open`, for a formal that takes its default
    static bool isOpen(const ExprP& actualp) {
        return !actualp || (actualp->kind == Expr::NAME && actualp->text == "open");
    }
    //! The formal of each actual, or an empty list if the call does not have the right ones
    struct Match final {
        bool ok = false;
        int conversions = 0;
        std::vector<std::size_t> formals;  // One for each actual
    };
    Match matchCall(const Declaration& decl, std::vector<ExprP>& actuals,
                    const std::vector<std::string>& formalNames) {
        Match out;
        if (actuals.size() > decl.formals.size()) return out;
        std::vector<bool> given(decl.formals.size());
        for (std::size_t i = 0; i < actuals.size(); ++i) {
            std::size_t formal = i;
            if (i < formalNames.size() && !formalNames[i].empty()) {
                for (formal = 0; formal < decl.formals.size(); ++formal) {
                    if (decl.formals[formal].name == formalNames[i]) break;
                }
                if (formal == decl.formals.size()) return out;
            }
            if (given[formal]) return out;
            if (!isOpen(actuals[i])) {
                const int cost = fits(options(*actuals[i]), decl.formals[formal].typep);
                if (cost < 0) return out;
                out.conversions += cost;
                given[formal] = true;
            }
            out.formals.push_back(formal);
        }
        for (std::size_t i = 0; i < given.size(); ++i) {
            if (!given[i] && !decl.formals[i].hasDefault) return out;
        }
        out.ok = true;
        return out;
    }
    static bool callableWithoutActuals(const Declaration& decl) {
        return decl.cls == NameClass::FUNCTION
               && std::all_of(decl.formals.begin(), decl.formals.end(),
                              [](const Declaration::Formal& f) { return f.hasDefault; });
    }

    //! An actual that stands for a range, so that the name is a slice
    bool isRange(const Expr& expr) {
        if (expr.kind == Expr::ATTR) return expr.text == "range" || expr.text == "reverse_range";
        const Denoted denoted = denote(expr);
        return !denoted.decls.empty() && denoted.decls[0]->cls == NameClass::TYPE;
    }
    //! `prefix(args)` for a prefix of an array type
    void addIndexed(Options& out, const TypeDef* prefixp, std::vector<ExprP>& args, Option option,
                    const bool call) {
        if (prefixp && prefixp->kind == TypeDef::ACCESS) prefixp = prefixp->elementp;
        if (!prefixp || prefixp->kind != TypeDef::ARRAY) return;
        option.prefixp = prefixp;
        if (args.size() == 1 && prefixp->isVector() && isRange(*args[0])) {
            option.typep = prefixp;
            option.role = call ? Expr::ROLE_CALL_SLICE : Expr::ROLE_SLICE;
            out.list.push_back(option);
            return;
        }
        if (args.size() != prefixp->indexes.size()) return;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const int cost = fits(options(*args[i]), prefixp->indexes[i]);
            if (cost < 0) return;
            option.conversions += cost;
        }
        option.typep = prefixp->elementp;
        option.role = call ? Expr::ROLE_CALL_INDEX : Expr::ROLE_INDEX;
        if (!option.typep) {
            out.any = Options::UNKNOWN;
            return;
        }
        out.list.push_back(option);
    }

    const Options& options(Expr& expr) {
        const auto it = m_options.find(&expr);
        if (it != m_options.end()) return it->second;
        Options found = findOptions(expr);
        return m_options[&expr] = std::move(found);
    }

    //! The meanings of a name that is used as a value
    Options nameOptions(Expr& expr, const DeclarationList& decls) {
        Options out;
        for (const Declaration* const declp : decls) {
            Option option{declp->typep};
            option.declp = declp;
            if (declp->isObject() || declp->cls == NameClass::LITERAL
                || declp->cls == NameClass::UNIT) {
                option.role = Expr::ROLE_VALUE;
            } else if (callableWithoutActuals(*declp)) {
                option.role = Expr::ROLE_CALL;
            } else {
                continue;
            }
            if (!declp->typep) return Options::unknown();
            out.list.push_back(option);
        }
        if (out.list.empty()) {
            const Declaration* const declp = decls[0];
            error(expr.flp,
                  declp->isSubprogram()
                      ? "no declaration of '" + declp->name + "' can be called here"
                            + std::string{" without actuals"}
                      : "'" + declp->name + "' is a " + declp->describe() + ", not a value");
            return Options::unknown();
        }
        return out;
    }

    //! Calls of overloaded subprograms with these operands
    Options callOptions(FileLine* const flp, const std::string& name, const DeclarationList& decls,
                        std::vector<ExprP>& actuals, const std::vector<std::string>& formalNames) {
        Options out;
        bool unknown = false;
        for (const ExprP& actualp : actuals) {
            if (!isOpen(actualp) && options(*actualp).any == Options::UNKNOWN) unknown = true;
        }
        for (const Declaration* const declp : decls) {
            if (declp->cls != NameClass::FUNCTION) continue;
            const Match match = matchCall(*declp, actuals, formalNames);
            if (!match.ok) continue;
            if (!declp->typep) return Options::unknown();
            Option option{declp->typep};
            option.declp = declp;
            option.role = Expr::ROLE_CALL;
            option.conversions = match.conversions;
            // The quotient of two values of a physical type (9.3.6)
            option.convertible = declp->typep == m_universalIntegerp && name == "/"
                                 && declp->formals[0].typep->kind == TypeDef::PHYSICAL;
            out.list.push_back(option);
        }
        if (unknown && out.list.size() != 1) return Options::unknown();
        if (!out.list.empty()) return out;
        std::string types;
        for (const ExprP& actualp : actuals) {
            types += (types.empty() ? "" : ", ") + typesOf(actualp.get());
        }
        error(flp,
              (isOperatorName(name) || formalNames.empty() ? "no operator '" : "no function '")
                  + name + "' for (" + types + ") is visible here");
        return Options::unknown();
    }

    //! The functions that an operator can denote
    DeclarationList operatorDecls(const Expr& expr) {
        if (!expr.prefix.empty()) return denote(joined(expr.prefix, expr.text)).decls;
        const DeclarationList& decls = lookup(expr.text);
        if (!expr.implied) return decls;
        DeclarationList out;
        for (const Declaration* const declp : decls) {
            if (declp->standard) out.push_back(declp);
        }
        return out;
    }
    Options operatorOptions(Expr& expr) {
        std::vector<ExprP> operands;
        // Lend the operands to the call
        operands.push_back(std::move(expr.a));
        if (expr.b) operands.push_back(std::move(expr.b));
        Options out = callOptions(expr.flp, expr.text, operatorDecls(expr), operands, {});
        expr.a = std::move(operands[0]);
        if (operands.size() > 1) expr.b = std::move(operands[1]);
        return out;
    }

    Options indexOptions(Expr& expr) {
        Options out;
        const Denoted denoted = denote(*expr.a);
        bool subprogram = false;
        if (!denoted.decls.empty()) {
            const Declaration* const firstp = denoted.decls[0];
            if (firstp->cls == NameClass::TYPE) {
                if (expr.args.size() != 1) {
                    error(expr.flp, "a type conversion has one operand");
                    return Options::unknown();
                }
                Options conversion = one(firstp->typep, firstp);
                if (!conversion.list.empty()) conversion.list[0].role = Expr::ROLE_CONVERSION;
                return conversion;
            }
            for (const Declaration* const declp : denoted.decls) {
                Option option{declp->typep};
                option.declp = declp;
                if (declp->isObject()) {
                    if (!declp->typep) return Options::unknown();
                    addIndexed(out, declp->typep, expr.args, option, false);
                    continue;
                }
                if (declp->cls != NameClass::FUNCTION) continue;
                subprogram = true;
                if (!declp->typep) return Options::unknown();
                const Match match = matchCall(*declp, expr.args, {});
                if (match.ok) {
                    option.role = Expr::ROLE_CALL;
                    option.conversions = match.conversions;
                    out.list.push_back(option);
                }
                if (callableWithoutActuals(*declp)) {
                    addIndexed(out, declp->typep, expr.args, option, true);
                }
            }
        } else if (expr.a->kind == Expr::NAME) {
            error(expr.a->flp, whyInvisible(expr.a->text));
            return Options::unknown();
        } else {
            const Options& prefix = options(*expr.a);
            if (prefix.any == Options::UNKNOWN) return Options::unknown();
            for (const Option& prefixOption : prefix.list) {
                Option option{nullptr};
                option.conversions = prefixOption.conversions;
                addIndexed(out, prefixOption.typep, expr.args, option, false);
            }
        }
        if (!out.list.empty() || out.any != Options::NONE) return out;
        std::string types;
        bool unknown = false;
        for (const ExprP& argp : expr.args) {
            if (argp && isRange(*argp)) {
                types += (types.empty() ? "" : ", ") + std::string{"range"};
                continue;
            }
            unknown |= options(*argp).any == Options::UNKNOWN;
            types += (types.empty() ? "" : ", ") + typesOf(argp.get());
        }
        if (unknown) return Options::unknown();
        const std::string name = expr.a->text.empty() ? "prefix" : "'" + expr.a->text + "'";
        if (subprogram) {
            error(expr.flp, "no function " + name + " for (" + types + ") is visible here");
        } else {
            error(expr.flp, name + " cannot be indexed with (" + types + ")");
        }
        return Options::unknown();
    }

    //! The type of the prefix of an attribute, and whether the prefix is that type itself
    struct Prefix final {
        const TypeDef* typep = nullptr;
        bool isType = false;
        const Declaration* declp = nullptr;
    };
    Prefix attributePrefix(Expr& expr) {
        Prefix out;
        if (expr.kind == Expr::ATTR
            && (expr.text == "base" || expr.text == "subtype" || expr.text == "element")) {
            out = attributePrefix(*expr.a);
            out.isType = true;
            if (expr.text == "element") {
                if (out.typep && out.typep->kind != TypeDef::ARRAY) {
                    error(expr.flp, "'element of a type that is no array");
                    out.typep = nullptr;
                } else if (out.typep) {
                    out.typep = out.typep->elementp;
                }
            }
            expr.basep = out.typep;
            return out;
        }
        const Denoted denoted = denote(expr);
        if (!denoted.decls.empty()) {
            const Declaration* const declp = denoted.decls[0];
            out.declp = declp;
            if (declp->cls == NameClass::TYPE) {
                traceUse(expr.flp, declp);
                expr.declp = declp;
                expr.basep = out.typep = declp->typep;
                expr.role = Expr::ROLE_TYPE;
                out.isType = true;
                return out;
            }
            if (!declp->isObject() && declp->cls != NameClass::FUNCTION) return out;
        }
        settle(expr, nullptr);
        out.typep = expr.basep;
        if (out.typep && out.typep->kind == TypeDef::ACCESS) out.typep = out.typep->elementp;
        return out;
    }

    //! The type of the values between the bounds that an attribute gives: of a scalar type, or
    //! the index of one dimension of an array
    const TypeDef* rangeOf(const Expr& attr, const TypeDef& type) {
        if (type.isScalar() && attr.text != "length") return &type;
        if (type.kind != TypeDef::ARRAY) {
            error(attr.flp, "'" + attr.text + " of " + typeName(&type) + ", which is no array");
            return nullptr;
        }
        const int64_t dimension = attr.args.empty() || attr.args[0]->kind != Expr::INT_LIT
                                      ? 1
                                      : attr.args[0]->intValue;
        if (dimension < 1 || dimension > static_cast<int64_t>(type.indexes.size())) {
            error(attr.flp, typeName(&type) + " has no dimension " + std::to_string(dimension));
            return nullptr;
        }
        return type.indexes[static_cast<std::size_t>(dimension - 1)];
    }
    Options attributeOptions(Expr& expr) {
        const std::string& name = expr.text;
        static const std::set<std::string> pathNames{"instance_name", "path_name", "simple_name"};
        if (pathNames.count(name)) return one(m_stringp);
        const Prefix prefix = attributePrefix(*expr.a);
        const auto settleArgs = [&](const TypeDef* const wantp) {
            for (ExprP& argp : expr.args) settle(*argp, wantp);
        };
        static const std::set<std::string> bounds{"left", "right", "high", "low"};
        static const std::set<std::string> functions{"image", "pos",  "value",  "val",
                                                     "succ",  "pred", "leftof", "rightof"};
        if (functions.count(name) && expr.args.size() != 1) {
            error(expr.flp, "'" + name + " needs one operand");
            return Options::unknown();
        }
        const TypeDef* const typep = prefix.typep;
        if (name == "length" || name == "ascending" || bounds.count(name)) {
            settleArgs(m_universalIntegerp);
            const TypeDef* const rangep = typep ? rangeOf(expr, *typep) : nullptr;
            if (name == "length") return universal(m_universalIntegerp);
            if (name == "ascending") return one(m_booleanp);
            return one(rangep);
        }
        if (name == "image" || name == "pos") {
            settleArgs(typep);
            return name == "image" ? one(m_stringp) : universal(m_universalIntegerp);
        }
        if (name == "value") {
            settleArgs(m_stringp);
            return one(typep);
        }
        if (name == "val") {
            for (ExprP& argp : expr.args) {
                settle(*argp, nullptr);
                if (argp->basep && !argp->basep->isInteger()) {
                    error(argp->flp, "the operand of 'val is not an integer");
                }
            }
            return one(typep);
        }
        if (name == "succ" || name == "pred" || name == "leftof" || name == "rightof") {
            settleArgs(typep);
            return one(typep);
        }
        static const std::set<std::string> booleans{"event", "active", "stable", "quiet",
                                                    "driving"};
        if (name == "delayed" || name == "stable" || name == "quiet") settleArgs(m_timep);
        if (booleans.count(name)) return one(m_booleanp);
        if (name == "delayed" || name == "last_value" || name == "driving_value") {
            return one(typep);
        }
        if (name == "last_event" || name == "last_active") return one(m_timep);
        if (name == "transaction") return one(m_all.predefinedp("bit"));
        if (name == "range" || name == "reverse_range") {
            error(expr.flp, "'" + name + " is a range, not a value");
            return Options::unknown();
        }
        unsupported(expr.flp, "attribute '" + name);
        return Options::unknown();
    }

    Options selectedOptions(Expr& expr) {
        const Denoted denoted = denote(expr);
        if (!denoted.decls.empty()) return nameOptions(expr, denoted.decls);
        // What the prefix names is no value, so this is not a record element
        const Denoted prefix = denote(*expr.a);
        if (prefix.regionp || prefix.library) {
            const Expr* rootp = &expr;
            while (rootp->a) rootp = rootp->a.get();
            const bool root = lookup(rootp->text).empty() && rootp == expr.a.get();
            error(expr.flp, root && !packageRegionp("", rootp->text)
                                ? whyInvisible(rootp->text)
                                : "'" + expr.a->text + "' declares no '" + expr.text + "'");
            return Options::unknown();
        }
        const Options& prefixes = options(*expr.a);
        if (prefixes.any == Options::UNKNOWN) return Options::unknown();
        Options out;
        for (const Option& prefixOption : prefixes.list) {
            Option option{nullptr};
            option.conversions = prefixOption.conversions;
            const TypeDef* typep = prefixOption.typep;
            option.prefixp = typep;
            option.role = Expr::ROLE_FIELD;
            if (typep->kind == TypeDef::ACCESS) {
                if (!typep->elementp) return Options::unknown();
                if (expr.text == "all") {
                    option.typep = typep->elementp;
                    out.list.push_back(option);
                    continue;
                }
                typep = typep->elementp;
            }
            const std::size_t field = typep->fieldIndex(expr.text);
            if (field == typep->fields.size()) continue;
            option.typep = typep->fields[field].second;
            if (!option.typep) return Options::unknown();
            out.list.push_back(option);
        }
        if (out.list.empty()) {
            error(expr.flp, typesOf(expr.a.get()) + " has no element '" + expr.text + "'");
            return Options::unknown();
        }
        return out;
    }

    Options findOptions(Expr& expr) {
        Options out;
        switch (expr.kind) {
        case Expr::INT_LIT: return universal(m_universalIntegerp);
        case Expr::REAL_LIT: return universal(m_universalRealp);
        case Expr::BITS_LIT:
        case Expr::STRING_LIT: out.any = Options::STRING; return out;
        case Expr::AGG_OTHERS:
        case Expr::AGG_POSITIONAL:
        case Expr::AGG_NAMED: out.any = Options::COMPOSITE; return out;
        case Expr::UNAFFECTED: return Options::unknown();
        case Expr::PHYS_LIT:
        case Expr::TRUE_LIT:
        case Expr::FALSE_LIT:
        case Expr::CHAR_LIT:
        case Expr::NAME: {
            const std::string name = expr.kind == Expr::TRUE_LIT    ? "true"
                                     : expr.kind == Expr::FALSE_LIT ? "false"
                                     : expr.kind == Expr::CHAR_LIT
                                         ? std::string{"'"} + expr.charValue + "'"
                                         : expr.text;
            if (expr.kind == Expr::NAME && name == "null") {
                out.any = Options::ACCESS;
                return out;
            }
            const DeclarationList& decls = lookup(name);
            if (decls.empty()) {
                error(expr.flp, whyInvisible(name));
                return Options::unknown();
            }
            if (expr.kind == Expr::PHYS_LIT && decls[0]->cls != NameClass::UNIT) {
                error(expr.flp, "'" + name + "' is not a unit");
                return Options::unknown();
            }
            return nameOptions(expr, decls);
        }
        case Expr::PAREN: return Options{options(*expr.a)};
        case Expr::UNARY:
        case Expr::BINARY: return operatorOptions(expr);
        case Expr::INDEX: return indexOptions(expr);
        case Expr::CALL: {
            const DeclarationList decls = expr.a ? denote(*expr.a).decls : lookup(expr.text);
            if (decls.empty()) {
                error(expr.flp, whyInvisible(expr.text));
                return Options::unknown();
            }
            return callOptions(expr.flp, expr.text, decls, expr.args,
                               expr.formalNames.empty() ? std::vector<std::string>{""}
                                                        : expr.formalNames);
        }
        case Expr::SLICE: {
            const Denoted denoted = denote(*expr.a);
            const auto add
                = [&](const TypeDef* typep, const Declaration* const declp, const bool call) {
                      if (typep && typep->kind == TypeDef::ACCESS) typep = typep->elementp;
                      if (!typep) {
                          out.any = Options::UNKNOWN;
                      } else if (typep->isVector()) {
                          Option option{typep};
                          option.declp = declp;
                          option.prefixp = typep;
                          option.role = call ? Expr::ROLE_CALL_SLICE : Expr::ROLE_SLICE;
                          out.list.push_back(option);
                      }
                  };
            if (!denoted.decls.empty()) {
                for (const Declaration* const declp : denoted.decls) {
                    if (declp->isObject()) add(declp->typep, declp, false);
                    if (callableWithoutActuals(*declp)) add(declp->typep, declp, true);
                }
            } else {
                const Options& prefixes = options(*expr.a);
                if (prefixes.any == Options::UNKNOWN) return Options::unknown();
                for (const Option& option : prefixes.list) add(option.typep, nullptr, false);
            }
            if (out.list.empty() && out.any == Options::NONE) {
                error(expr.flp, "the prefix of a slice is not a one-dimensional array");
                return Options::unknown();
            }
            return out;
        }
        case Expr::ATTR: return attributeOptions(expr);
        case Expr::QUAL:
            out = one(typeOfMark(joined(expr.prefix, expr.text), expr.flp));
            if (!out.list.empty()) out.list[0].role = Expr::ROLE_QUALIFIED;
            return out;
        case Expr::SELECTED: return selectedOptions(expr);
        case Expr::EXTERNAL:
            return one(expr.typeSpec ? bindType(const_cast<TypeSpec&>(*expr.typeSpec)) : nullptr);
        }
        return Options::unknown();
    }

    //==================================================================
    // The one type that the context allows

    //! Bind an expression. A null type means that the context gives none, so there must be one
    //! only.
    void settle(Expr& expr, const TypeDef* wantp) {
        if (expr.kind == Expr::PAREN) {
            settle(*expr.a, wantp);
            expr.basep = expr.a->basep;
            expr.role = Expr::ROLE_VALUE;
            return;
        }
        const Options found = options(expr);  // A copy, as binding operands adds others
        if (found.any == Options::UNKNOWN) {
            ++m_unknown;
            expr.basep = wantp;
            return;
        }
        ++m_bound;
        if (found.any != Options::NONE) {
            if (!wantp) {
                error(expr.flp,
                      "the type of " + typesOf(&expr) + " does not follow from its context");
            } else if (fits(found, wantp) < 0) {
                error(expr.flp, typesOf(&expr) + " where " + typeName(wantp) + " is needed");
            } else {
                expr.basep = wantp;
                if (found.any == Options::STRING) checkString(expr, *wantp);
                if (found.any == Options::COMPOSITE) settleAggregate(expr, *wantp, 0);
            }
            return;
        }
        std::vector<const Option*> best;
        int cost = -1;
        for (const Option& option : found.list) {
            const int now = wantp ? fits(option, wantp) : option.conversions;
            if (now < 0 || (cost >= 0 && now > cost)) continue;
            if (now != cost) best.clear();
            cost = now;
            best.push_back(&option);
        }
        if (best.empty()) {
            error(expr.flp,
                  "this has " + typesOf(&expr) + ", where " + typeName(wantp) + " is needed");
            return;
        }
        if (best.size() > 1) {
            std::string text;
            for (const Option* const optionp : best) {
                text += (text.empty() ? "" : ", ")
                        + (optionp->declp ? optionp->declp->describe() : typeName(optionp->typep));
            }
            error(expr.flp, "ambiguous: " + text);
            return;
        }
        const Option& chosen = *best[0];
        expr.basep = wantp ? wantp : chosen.typep;
        expr.declp = chosen.declp;
        expr.role = chosen.role;
        if (chosen.declp && expr.kind != Expr::QUAL) {
            traceUse(expr.kind == Expr::INDEX ? expr.a->flp : expr.flp, chosen.declp,
                     expr.kind == Expr::BINARY || expr.kind == Expr::UNARY);
        }
        settleOperands(expr, chosen);
    }

    void settleActuals(const Declaration& decl, std::vector<ExprP>& actuals,
                       const std::vector<std::string>& formalNames) {
        const Match match = matchCall(decl, actuals, formalNames);
        for (std::size_t i = 0; i < actuals.size(); ++i) {
            if (!isOpen(actuals[i])) { settle(*actuals[i], decl.formals[match.formals[i]].typep); }
        }
    }
    void settleIndexes(const TypeDef& prefix, std::vector<ExprP>& args) {
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (args.size() == 1 && isRange(*args[0])) {
                bindRangeName(*args[0], prefix.indexes[0]);
            } else {
                settle(*args[i], prefix.indexes[i]);
            }
        }
    }
    //! The prefix of a name that has a type of its own
    void settlePrefix(Expr& prefix, const Option& chosen) {
        if (chosen.declp) {
            traceUse(prefix.flp, chosen.declp);
            prefix.declp = chosen.declp;
            prefix.basep = chosen.declp->typep;
            prefix.role = chosen.declp->isObject() ? Expr::ROLE_VALUE : Expr::ROLE_CALL;
            return;
        }
        const Options& found = options(prefix);
        for (const Option& option : found.list) {
            const TypeDef* const typep = option.typep;
            if (typep == chosen.prefixp
                || (typep && typep->kind == TypeDef::ACCESS
                    && typep->elementp == chosen.prefixp)) {
                settle(prefix, typep);
                return;
            }
        }
    }

    void settleOperands(Expr& expr, const Option& chosen) {
        switch (expr.kind) {
        case Expr::UNARY:
        case Expr::BINARY:
            settle(*expr.a, chosen.declp->formals[0].typep);
            if (expr.b) settle(*expr.b, chosen.declp->formals[1].typep);
            break;
        case Expr::CALL:
            settleActuals(*chosen.declp, expr.args, expr.formalNames);
            if (expr.a) expr.a->declp = chosen.declp;
            break;
        case Expr::INDEX:
            if (chosen.role == Expr::ROLE_CONVERSION) {
                expr.a->declp = chosen.declp;
                expr.a->role = Expr::ROLE_TYPE;
                expr.a->basep = chosen.typep;
                settle(*expr.args[0], nullptr);
                checkConversion(expr, *chosen.typep, expr.args[0]->basep);
                break;
            }
            if (chosen.role == Expr::ROLE_CALL) {
                settleActuals(*chosen.declp, expr.args, {});
                expr.a->declp = chosen.declp;
                expr.a->role = Expr::ROLE_CALL;
                break;
            }
            settlePrefix(*expr.a, chosen);
            settleIndexes(*chosen.prefixp, expr.args);
            break;
        case Expr::SLICE:
            settlePrefix(*expr.a, chosen);
            if (!expr.prefix.empty()) (void)typeOfMark(expr.prefix, expr.flp);
            settle(*expr.b, chosen.prefixp->indexes[0]);
            settle(*expr.c, chosen.prefixp->indexes[0]);
            break;
        case Expr::SELECTED:
            if (chosen.role == Expr::ROLE_FIELD) settlePrefix(*expr.a, chosen);
            break;
        case Expr::QUAL: settle(*expr.a, chosen.typep); break;
        default: break;
        }
    }

    void checkString(const Expr& expr, const TypeDef& want) {
        for (const char c : expr.spelling) {
            const std::string literal = std::string{"'"} + c + "'";
            const auto& literals = want.elementp->literals;
            if (std::find(literals.begin(), literals.end(), literal) != literals.end()) continue;
            error(expr.flp,
                  "the character " + literal + " is not a value of " + typeName(want.elementp));
            return;
        }
    }

    //! Whether a type conversion between two types exists (9.3.6)
    static bool isCloselyRelated(const TypeDef* const ap, const TypeDef* const bp) {
        if (!ap || !bp || ap == bp) return true;
        if (ap->isNumeric() && bp->isNumeric()) return true;
        if (ap->kind != TypeDef::ARRAY || bp->kind != TypeDef::ARRAY
            || ap->indexes.size() != bp->indexes.size()) {
            return false;
        }
        return isCloselyRelated(ap->elementp, bp->elementp);
    }
    void checkConversion(const Expr& expr, const TypeDef& to, const TypeDef* const fromp) {
        if (isCloselyRelated(&to, fromp)) return;
        error(expr.flp, "no conversion from " + typeName(fromp) + " to " + typeName(&to));
    }

    static bool isOthers(const Expr& expr) {
        return expr.kind == Expr::NAME && expr.text == "others";
    }
    //! Bind the elements of an aggregate, of an array from its given dimension on (9.3.3)
    void settleAggregate(Expr& expr, const TypeDef& type, const std::size_t dimension) {
        expr.basep = &type;
        if (type.kind == TypeDef::RECORD) return settleRecord(expr, type);
        const bool last = dimension + 1 == type.indexes.size();
        const auto element = [&](Expr& value, const bool range) {
            if (!last) {
                // The rest of the dimensions: another aggregate, or a string for the last one
                if (value.kind == Expr::AGG_OTHERS || value.kind == Expr::AGG_POSITIONAL
                    || value.kind == Expr::AGG_NAMED) {
                    settleAggregate(value, type, dimension + 1);
                } else if (value.kind != Expr::BITS_LIT && value.kind != Expr::STRING_LIT) {
                    error(value.flp, "a dimension of an array aggregate is not an aggregate");
                }
                return;
            }
            // Several elements at once: a part of the same type
            const bool part = dimension == 0 && range && fits(options(value), type.elementp) < 0
                              && fits(options(value), &type) >= 0;
            settle(value, part ? &type : type.elementp);
            if (part) value.role = Expr::ROLE_PART;
        };
        if (expr.kind == Expr::AGG_OTHERS) return element(*expr.a, false);
        for (std::size_t i = 0; i < expr.args.size(); ++i) {
            const bool named = expr.kind == Expr::AGG_NAMED && !expr.choices[i].empty();
            bool range = !named;
            if (named) {
                for (ExprP& choicep : expr.choices[i]) {
                    if (isOthers(*choicep)) continue;
                    range |= bindChoice(*choicep, type.indexes[dimension]);
                }
            }
            element(*expr.args[i], range);
        }
    }
    void settleRecord(Expr& expr, const TypeDef& type) {
        std::vector<bool> given(type.fields.size());
        const auto element = [&](Expr& value, const std::size_t field) {
            if (given[field]) {
                error(value.flp,
                      "the aggregate gives two values for '" + type.fields[field].first + "'");
            }
            given[field] = true;
            settle(value, type.fields[field].second);
        };
        if (expr.kind == Expr::AGG_OTHERS) {
            if (!type.fields.empty()) element(*expr.a, 0);
            return;
        }
        for (std::size_t i = 0; i < expr.args.size(); ++i) {
            const bool named = expr.kind == Expr::AGG_NAMED && !expr.choices[i].empty();
            if (!named) {
                if (i >= type.fields.size()) {
                    error(expr.args[i]->flp, typeName(&type) + " has no more elements");
                    return;
                }
                element(*expr.args[i], i);
                continue;
            }
            for (ExprP& choicep : expr.choices[i]) {
                if (isOthers(*choicep)) {
                    const auto it = std::find(given.begin(), given.end(), false);
                    if (it != given.end()) {
                        element(*expr.args[i], static_cast<std::size_t>(it - given.begin()));
                    }
                    given.assign(given.size(), true);
                    continue;
                }
                const std::size_t field = type.fieldIndex(choicep->text);
                if (choicep->kind != Expr::NAME || field == type.fields.size()) {
                    error(choicep->flp,
                          typeName(&type) + " has no element '" + choicep->text + "'");
                    continue;
                }
                choicep->role = Expr::ROLE_FIELD;
                choicep->basep = type.fields[field].second;
                element(*expr.args[i], field);
            }
        }
        for (std::size_t i = 0; i < given.size(); ++i) {
            if (given[i]) continue;
            error(expr.flp, "the aggregate gives no value for '" + type.fields[i].first + "'");
            return;
        }
    }

    //==================================================================
    // Complete expressions

    //! Bind an expression whose context gives a type, or null if it gives none
    void bind(const ExprP& exprp, const TypeDef* const wantp) {
        if (!exprp) return;
        m_options.clear();
        settle(*exprp, wantp);
    }
    //! An expression whose type is known from the context, but which could not be found
    void bindIgnored(const ExprP& exprp) {
        if (!exprp) return;
        m_options.clear();
        (void)options(*exprp);
    }
    void bindOr(const ExprP& exprp, const TypeDef* const wantp) {
        if (wantp) {
            bind(exprp, wantp);
        } else {
            bindIgnored(exprp);
        }
    }
    //! A condition: boolean, or another type through `??` (9.2.9)
    void bindCondition(const ExprP& exprp) {
        if (!exprp) return;
        m_options.clear();
        const Options& found = options(*exprp);
        if (found.any == Options::UNKNOWN) return;
        if (fits(found, m_booleanp) >= 0) return settle(*exprp, m_booleanp);
        std::vector<const Declaration*> decls;
        for (const Declaration* const declp : lookup("??")) {
            if (declp->formals.size() == 1 && declp->typep == m_booleanp
                && fits(found, declp->formals[0].typep) >= 0) {
                decls.push_back(declp);
            }
        }
        if (decls.size() != 1) {
            error(exprp->flp, decls.empty()
                                  ? "the condition has " + typesOf(exprp.get()) + ", not boolean"
                                  : "ambiguous condition");
            return;
        }
        exprp->conditionp = decls[0];
        settle(*exprp, decls[0]->formals[0].typep);
    }

    //! `t`, `x'range` where a range is needed; a null type takes that of the range
    const TypeDef* bindRangeName(Expr& expr, const TypeDef* const wantp) {
        const TypeDef* typep = nullptr;
        if (expr.kind == Expr::ATTR && (expr.text == "range" || expr.text == "reverse_range")) {
            const Prefix prefix = attributePrefix(*expr.a);
            for (ExprP& argp : expr.args) settle(*argp, m_universalIntegerp);
            if (!prefix.typep) return wantp;
            typep = rangeOf(expr, *prefix.typep);
            if (!typep) return wantp;
        } else {
            const Denoted denoted = denote(expr);
            if (denoted.decls.empty() || denoted.decls[0]->cls != NameClass::TYPE) {
                error(expr.flp, "a range is needed here");
                return wantp;
            }
            traceUse(expr.flp, denoted.decls[0]);
            expr.declp = denoted.decls[0];
            typep = denoted.decls[0]->typep;
        }
        expr.basep = typep;
        expr.role = Expr::ROLE_TYPE;
        if (wantp && typep && typep != wantp) {
            error(expr.flp, "a range of " + typeName(typep) + " where one of " + typeName(wantp)
                                + " is needed");
        }
        return typep;
    }
    //! Both bounds of a discrete range have one type. Without another context, universal bounds
    //! are integers (5.3.2.2).
    const TypeDef* bindRange(const ExprP& leftp, const ExprP& rightp, const TypeDef* wantp) {
        if (!leftp) return wantp;
        m_options.clear();
        if (!rightp) {
            const TypeDef* const typep = bindRangeName(*leftp, wantp);
            if (typep && !typep->isDiscrete() && typep->kind != TypeDef::GENERIC) {
                error(leftp->flp, "a range of " + typeName(typep) + ", which is not discrete");
            }
            return typep;
        }
        if (!wantp) {
            const Options& left = options(*leftp);
            const Options& right = options(*rightp);
            if (left.any == Options::UNKNOWN || right.any == Options::UNKNOWN) return nullptr;
            if (fits(left, m_universalIntegerp) >= 0 && fits(right, m_universalIntegerp) >= 0) {
                settle(*leftp, m_universalIntegerp);
                settle(*rightp, m_universalIntegerp);
                return m_integerp;
            }
        }
        if (!wantp) {
            const Options& left = options(*leftp);
            const Options& right = options(*rightp);
            int cost = -1;
            std::set<const TypeDef*> types{m_integerp};
            for (const Options* const sidep : {&left, &right}) {
                for (const Option& option : sidep->list) types.insert(option.typep);
            }
            bool ambiguous = false;
            for (const TypeDef* const typep : types) {
                if (!typep || !typep->isDiscrete()) continue;
                const int a = fits(left, typep);
                const int b = fits(right, typep);
                if (a < 0 || b < 0) continue;
                if (cost >= 0 && a + b > cost) continue;
                ambiguous = a + b == cost;
                cost = a + b;
                wantp = typep;
            }
            if (!wantp || ambiguous) {
                error(leftp->flp, std::string{ambiguous ? "ambiguous type of a range: "
                                                        : "the bounds of the range have "}
                                      + typesOf(leftp.get()) + " and " + typesOf(rightp.get()));
                return nullptr;
            }
        }
        settle(*leftp, wantp);
        settle(*rightp, wantp);
        return wantp;
    }
    //! A choice of a case or an array aggregate. Whether it is a range.
    bool bindChoice(Expr& choice, const TypeDef* const typep) {
        if (choice.kind == Expr::SLICE && !choice.a) {
            settle(*choice.b, typep);
            settle(*choice.c, typep);
            choice.basep = typep;
            return true;
        }
        if (isRange(choice)) {
            (void)bindRangeName(choice, typep);
            return true;
        }
        settle(choice, typep);
        return false;
    }

    //! A subtype indication: its base type, after binding its constraints
    const TypeDef* bindType(TypeSpec& type) {
        m_options.clear();
        const TypeDef* typep = nullptr;
        const DeclarationList resolutions
            = type.resolution.empty()
                  ? DeclarationList{}
                  : denote(joined(type.resolutionPrefix, type.resolution)).decls;
        if (!type.objectName.empty()) {
            ExprP namep;
            Expr* objectp = nullptr;
            if (type.objectPrefix) {
                objectp = const_cast<Expr*>(type.objectPrefix.get());
            } else {
                for (const std::string& name : joined(type.prefix, type.objectName)) {
                    ExprP nextp = std::make_unique<Expr>(namep ? Expr::SELECTED : Expr::NAME);
                    nextp->flp = type.flp;
                    nextp->text = nextp->spelling = name;
                    nextp->a = std::move(namep);
                    namep = std::move(nextp);
                }
                objectp = namep.get();
            }
            typep = attributePrefix(*objectp).typep;
            if (type.elementMark && typep) {
                if (typep->kind != TypeDef::ARRAY) {
                    error(type.flp, "'element of " + typeName(typep) + ", which is no array");
                }
                typep = typep->kind == TypeDef::ARRAY ? typep->elementp : nullptr;
            }
            m_options.clear();
        } else if (!type.mark.empty()) {
            typep = typeOfMark(joined(type.prefix, type.mark), type.flp);
        }
        type.basep = typep;
        if (!type.resolution.empty()) checkResolution(type, resolutions, typep);
        bindConstraint(type, typep);
        return typep;
    }
    //! The resolution function of a subtype takes an array of its values (4.6). Written without
    //! parentheses, it is for the whole value.
    void checkResolution(const TypeSpec& type, const DeclarationList& decls,
                         const TypeDef* const typep) {
        if (decls.empty()) return error(type.flp, whyInvisible(type.resolution));
        const bool found = std::any_of(decls.begin(), decls.end(), [&](const auto* const declp) {
            if (declp->cls != NameClass::FUNCTION || declp->formals.size() != 1) return false;
            const TypeDef* const formalp = declp->formals[0].typep;
            return !typep || !formalp
                   || (declp->typep == typep && formalp->kind == TypeDef::ARRAY
                       && formalp->indexes.size() == 1 && formalp->elementp == typep);
        });
        if (!found) {
            error(type.flp,
                  "'" + type.resolution + "' is no resolution function for " + typeName(typep));
        }
    }
    void bindConstraint(TypeSpec& type, const TypeDef* const typep) {
        std::size_t dimension = 0;
        const TypeDef* levelp = typep;
        const auto nextIndex = [&]() -> const TypeDef* {
            if (!levelp) return nullptr;
            if (levelp->kind == TypeDef::ACCESS) levelp = levelp->elementp;
            if (levelp && levelp->kind == TypeDef::ARRAY && dimension == levelp->indexes.size()) {
                levelp = levelp->elementp;
                dimension = 0;
            }
            if (!levelp || levelp->kind != TypeDef::ARRAY) return nullptr;
            return levelp->indexes[dimension++];
        };
        const auto constrain = [&](TypeSpec& part, const bool outer) {
            for (TypeSpec::MemberConstraint& member : part.memberConstraints) {
                if (levelp && levelp->kind == TypeDef::ARRAY) levelp = levelp->elementp;
                bindMember(member, levelp);
            }
            if (!part.constraintMark.empty()) {
                const TypeDef* const indexp = nextIndex();
                const TypeDef* const markp = typeOfMark({part.constraintMark}, part.flp);
                if (indexp && markp && indexp != markp) {
                    error(part.flp, "an index of " + typeName(markp) + " where one of "
                                        + typeName(indexp) + " is needed");
                }
            }
            if (!part.hasRange || !part.left) return;
            if (!part.rangeMark.empty()) (void)typeOfMark(part.rangeMark, part.flp);
            const TypeDef* const wantp
                = outer && levelp && levelp->isScalar() ? levelp : nextIndex();
            if (wantp && !wantp->isDiscrete()) {  // A range of a real or physical type
                bind(part.left, wantp);
                bind(part.right, wantp);
            } else if (wantp || !typep) {
                (void)bindRange(part.left, part.right, wantp);
            } else {
                error(part.flp, typeName(typep) + " cannot be constrained like this");
            }
        };
        constrain(type, true);
        for (TypeSpec& part : type.indexConstraints) {
            if (!part.hasRange && part.constraintMark.empty() && part.memberConstraints.empty()) {
                (void)nextIndex();  // `(open)`
                continue;
            }
            constrain(part, false);
        }
    }
    void bindMember(TypeSpec::MemberConstraint& member, const TypeDef* const recordp) {
        const TypeDef* typep = nullptr;
        if (recordp) {
            const std::size_t field = recordp->fieldIndex(member.name);
            if (field < recordp->fields.size()) {
                typep = recordp->fields[field].second;
            } else if (recordp->kind == TypeDef::RECORD) {
                error(nullptr, typeName(recordp) + " has no element '" + member.name + "'");
                return;
            }
        }
        for (TypeSpec::MemberConstraint& nested : member.nested) bindMember(nested, typep);
        const TypeDef* const indexp
            = typep && typep->kind == TypeDef::ARRAY ? typep->indexes[0] : nullptr;
        if (member.range) {
            m_options.clear();
            (void)bindRangeName(*member.range, indexp);
        }
        if (member.lo) (void)bindRange(member.lo, member.hi, indexp);
        for (TypeSpec& element : member.elementConstraints) {
            bindConstraint(element, typep ? typep->elementp : nullptr);
        }
    }

    //==================================================================
    // Declarations

    Declaration* declare(const NameClass cls, const std::string& name, FileLine* const flp,
                         const TypeDef* const typep = nullptr) {
        Declaration* const declp = m_all.newDecl(cls, name);
        declp->flp = flp;
        declp->typep = typep;
        add(declp);
        return declp;
    }
    //! Declare something in the innermost region, which may have no homograph of it (12.3)
    void add(const Declaration* const declp) {
        for (const Declaration* const otherp : m_regionp->declared(declp->name)) {
            if (otherp->implicit || m_regionp->isBorrowed(otherp)
                || !otherp->isHomograph(*declp)) {
                continue;
            }
            error(declp->flp, declp->describe() + " is declared twice in this region");
            return;
        }
        m_regionp->declare(declp);
    }

    void declareObjects(Decl& decl) {
        const NameClass cls = decl.kind == Decl::SIGNAL     ? NameClass::SIGNAL
                              : decl.kind == Decl::CONSTANT ? NameClass::CONSTANT
                              : decl.kind == Decl::VARIABLE ? NameClass::VARIABLE
                                                            : NameClass::FILE;
        const TypeDef* typep = nullptr;
        {
            Pending pending{m_regionp};
            for (const auto& name : decl.names) pending.add(name.first);
            typep = bindType(decl.type);
            if (decl.init) bindOr(decl.init, decl.kind == Decl::FILE ? m_stringp : typep);
        }
        for (const auto& name : decl.names) {
            Declaration* const declp = declare(cls, name.first, decl.flp, typep);
            if (cls != NameClass::CONSTANT || !m_regionp->extendsp) continue;
            // The full declaration of a deferred constant is the same constant (6.4.2.2)
            for (const Declaration* const p : m_regionp->extendsp->declared(name.first)) {
                if (p->cls == cls) declp->aliasOfp = p;
            }
        }
    }

    const TypeDef* declareType(TypeDecl& decl) {
        Pending pending{m_regionp};
        if (decl.kind != TypeDecl::PHYSICAL) pending.add(decl.name);
        TypeDef* defp = nullptr;
        const auto define = [&](const TypeDef::Kind kind) {
            defp = m_all.newType(kind);
            defp->name = decl.name;
            defp->scope = m_regionp->name;
            defp->regionp = m_regionp;
            defp->flp = decl.flp;
        };
        switch (decl.kind) {
        case TypeDecl::ENUM:
            define(TypeDef::ENUM);
            for (const auto& literal : decl.literals) {
                defp->literals.push_back(literal.first);
                declare(NameClass::LITERAL, literal.first, decl.flp, defp);
            }
            break;
        case TypeDecl::ARRAY: {
            define(TypeDef::ARRAY);
            defp->indexes.push_back(bindIndex(decl.index));
            for (TypeSpec& index : decl.indexes) defp->indexes.push_back(bindIndex(index));
            for (const TypeDef* const indexp : defp->indexes) {
                if (indexp && !indexp->isDiscrete() && indexp->kind != TypeDef::GENERIC) {
                    error(decl.flp, "an index of " + typeName(indexp) + ", which is not discrete");
                }
            }
            defp->elementp = bindType(decl.base);
            break;
        }
        case TypeDecl::RECORD:
            define(TypeDef::RECORD);
            for (TypeDecl::Member& member : decl.members) {
                const TypeDef* const typep = bindType(member.type);
                for (const auto& name : member.names) {
                    if (!defp->addField(name.first, typep)) {
                        error(decl.flp, "the record has two elements '" + name.first + "'");
                    }
                }
            }
            break;
        case TypeDecl::PHYSICAL:
            define(TypeDef::PHYSICAL);
            (void)bindRange(decl.base.left, decl.base.right, nullptr);
            for (TypeDecl::Unit& unit : decl.units) {
                bind(unit.value, defp);
                declare(NameClass::UNIT, unit.name, unit.flp, defp);
            }
            break;
        case TypeDecl::SUBTYPE: {
            if (!decl.isNumeric) return bindType(decl.base);
            m_options.clear();
            // Of any integer or of any floating-point type (5.2.3.1, 5.2.5.1)
            bool real = false;
            for (const ExprP* const boundp : {&decl.base.left, &decl.base.right}) {
                if (!*boundp) continue;
                bind(*boundp, nullptr);
                const TypeDef* const typep = (*boundp)->basep;
                real |= typep && typep->isReal();
                if (typep && !typep->isNumeric()) {
                    error((*boundp)->flp, "a bound of a numeric type has " + typeName(typep));
                }
            }
            define(real ? TypeDef::REAL : TypeDef::INTEGER);
            break;
        }
        case TypeDecl::VIEW: {
            const TypeDef* const typep = bindType(decl.base);
            for (TypeDecl::Member& member : decl.members) {
                if (member.isView) (void)viewDeclp(member.type);
            }
            return typep;
        }
        }
        m_regionp->addType(defp);
        return defp;
    }
    const TypeDef* bindIndex(TypeSpec& index) {
        if (index.mark.empty()) return bindRange(index.left, index.right, nullptr);
        const TypeDef* const typep = typeOfMark(joined(index.prefix, index.mark), index.flp);
        index.basep = typep;
        if (index.left) (void)bindRange(index.left, index.right, typep);
        return typep;
    }
    const Declaration* viewDeclp(const TypeSpec& mark) {
        const Denoted denoted = denote(joined(mark.prefix, mark.mark));
        if (denoted.decls.size() == 1 && denoted.decls[0]->cls == NameClass::VIEW) {
            return denoted.decls[0];
        }
        error(mark.flp, "'" + mark.mark + "' is not a view");
        return nullptr;
    }

    void declareAlias(AliasDecl& alias) {
        Declaration* declp = nullptr;
        const std::string name = foldedName(alias.name);
        {
            Pending pending{m_regionp};
            const bool operation = isOperatorName(name);
            if (!alias.hasSignature && !operation) pending.add(name);
            Expr& designator = *alias.designator;
            const TypeDef* typep = alias.mark.mark.empty() ? nullptr : bindType(alias.mark);
            m_options.clear();
            const bool converse = designator.kind == Expr::ATTR && designator.text == "converse";
            const Denoted denoted = denote(converse ? *designator.a : designator);
            if (alias.hasSignature) {
                std::vector<const TypeDef*> formals;
                for (TypeSpec& type : alias.signature) formals.push_back(bindType(type));
                const TypeDef* const resultp = alias.signatureReturn.mark.empty()
                                                   ? nullptr
                                                   : bindType(alias.signatureReturn);
                const Declaration* const targetp
                    = findProfile(denoted.decls, formals, resultp, true);
                if (!targetp) {
                    error(alias.flp,
                          "no declaration of '" + designator.text + "' has this signature");
                    return;
                }
                designator.declp = targetp;
                declp = m_all.newDecl(targetp->cls, name);
                declp->formals = targetp->formals;
                declp->typep = targetp->typep;
                declp->standard = targetp->standard;
                declp->aliasOfp = targetp;
            } else if (denoted.decls.empty() || denoted.decls[0]->isObject()
                       || denoted.decls[0]->isOverloadable()) {
                if (typep) {
                    settle(designator, typep);
                } else {
                    settle(designator, nullptr);
                    typep = designator.basep;
                }
                // The class of the object that the name starts with
                const Expr* rootp = &designator;
                while (rootp->a && !rootp->declp) rootp = rootp->a.get();
                const Declaration* const objectp = rootp->declp;
                declp = m_all.newDecl(
                    objectp && objectp->isObject() ? objectp->cls : NameClass::CONSTANT, name);
                if (rootp == &designator) declp->aliasOfp = objectp;
                declp->typep = typep;
            } else {
                const Declaration* const targetp = denoted.decls[0];
                designator.declp = targetp;
                declp = m_all.newDecl(targetp->cls, name);
                declp->typep = targetp->typep;
                declp->formals = targetp->formals;
                declp->generics = targetp->generics;
                declp->regionp = targetp->regionp;
                declp->aliasOfp = targetp;
            }
            declp->flp = alias.flp;
        }
        add(declp);
        if (declp->cls == NameClass::TYPE && declp->typep) m_regionp->addAliased(declp->typep);
    }
    //! The declaration with these parameter types, and this result unless `anyResult` leaves it
    //! open
    static const Declaration* findProfile(const DeclarationList& decls,
                                          const std::vector<const TypeDef*>& formals,
                                          const TypeDef* const resultp, const bool exact) {
        for (const Declaration* const declp : decls) {
            if (declp->cls == NameClass::LITERAL && formals.empty() && declp->typep == resultp) {
                return declp;
            }
            if (!declp->isSubprogram() || declp->formals.size() != formals.size()) continue;
            if (exact && declp->typep != resultp) continue;
            const bool same
                = std::equal(formals.begin(), formals.end(), declp->formals.begin(),
                             [](const TypeDef* const ap, const Declaration::Formal& b) {
                                 return ap == b.typep;
                             });
            if (same) return declp;
        }
        return nullptr;
    }

    //! The formals and the result of a specification. Its region holds the formals.
    void declareSpecification(const SubprogramDecl& spec, Declaration& decl,
                              Region* const regionp) {
        RegionScope scope{*this, regionp};
        std::vector<Declaration*> formals;
        {
            Pending pending{regionp};
            for (const FormalDecl& constFormal : spec.formals) {
                FormalDecl& formal = const_cast<FormalDecl&>(constFormal);
                for (const auto& name : formal.names) pending.add(name.first);
                const TypeDef* const typep = bindType(formal.type);
                if (formal.init) bindOr(formal.init, typep);
                for (const auto& name : formal.names) {
                    Declaration::Formal out;
                    out.name = name.first;
                    out.typep = typep;
                    out.flp = formal.flp;
                    out.cls = formal.cls;
                    if (out.cls == FormalDecl::CONSTANT && formal.mode != PortMode::IN) {
                        out.cls = FormalDecl::VARIABLE;
                    }
                    out.mode = formal.mode;
                    out.isFile = formal.isFile;
                    out.hasDefault = formal.init != nullptr;
                    decl.formals.push_back(out);
                    const NameClass cls = formal.isFile                     ? NameClass::FILE
                                          : out.cls == FormalDecl::SIGNAL   ? NameClass::SIGNAL
                                          : out.cls == FormalDecl::VARIABLE ? NameClass::VARIABLE
                                                                            : NameClass::CONSTANT;
                    Declaration* const objectp = m_all.newDecl(cls, name.first);
                    objectp->flp = formal.flp;
                    objectp->typep = typep;
                    formals.push_back(objectp);
                }
            }
            if (spec.kind == SubprogramDecl::FUNCTION) {
                decl.typep = bindType(const_cast<TypeSpec&>(spec.returnType));
            }
        }
        for (const Declaration* const formalp : formals) add(formalp);
    }

    void declareSubprogram(SubprogramDecl& subp) {
        const std::string name = foldedName(subp.name);
        const NameClass cls
            = subp.kind == SubprogramDecl::FUNCTION ? NameClass::FUNCTION : NameClass::PROCEDURE;
        Region* const regionp = m_all.newRegion(name, m_regionp);
        Declaration* declp = m_all.newDecl(cls, name);
        declp->flp = subp.flp;
        declareSpecification(subp, *declp, regionp);
        // A body completes its declaration, which may be in the package declaration
        const Declaration* earlierp = nullptr;
        for (Region* scopep = m_regionp; scopep && !earlierp; scopep = scopep->extendsp) {
            for (const Declaration* const p : scopep->declared(name)) {
                if (p->cls == cls && !p->implicit && !p->aliasOfp && p->sameProfile(*declp)) {
                    earlierp = p;
                }
            }
        }
        if (earlierp) {
            const bool twice = !subp.hasBody || !m_withBody[nullptr].insert(earlierp).second;
            if (twice) {
                error(subp.flp, earlierp->describe() + " is declared twice in this region");
            }
        } else {
            m_regionp->declare(declp);
            if (subp.hasBody) m_withBody[nullptr].insert(declp);
        }
        subp.declp = earlierp ? earlierp : declp;
        if (!subp.hasBody) return;
        RegionScope scope{*this, regionp};
        VL_RESTORER(m_returnp);
        m_returnp = declp->typep;
        declarePart(subp);
        bindBody(subp.body);
    }

    //! The items of a declarative part, in source order
    struct Item final {
        SourcePlace place;
        std::function<void()> bind;
    };
    template <typename T_Item, typename T_Func>
    static void addItems(std::vector<Item>& items, std::vector<T_Item>& nodes, T_Func func) {
        for (T_Item& node : nodes) {
            items.push_back({node.place.begin, [&node, func]() { func(node); }});
        }
    }
    static void inOrder(std::vector<Item>& items) {
        std::stable_sort(items.begin(), items.end(),
                         [](const Item& a, const Item& b) { return a.place.isBefore(b.place); });
        for (const Item& item : items) item.bind();
    }
    template <typename T_Part>
    void addPart(std::vector<Item>& items, T_Part& part) {
        addItems(items, part.decls, [this](Decl& decl) { declareObjects(decl); });
        addItems(items, part.types, [this](TypeDecl& decl) {
            const TypeDef* const typep = declareType(decl);
            declare(decl.kind == TypeDecl::VIEW ? NameClass::VIEW : NameClass::TYPE, decl.name,
                    decl.flp, typep);
        });
        addItems(items, part.aliases, [this](AliasDecl& alias) { declareAlias(alias); });
        addItems(items, part.subprograms,
                 [this](SubprogramDecl& subp) { declareSubprogram(subp); });
    }
    template <typename T_Part>
    void addFiles(std::vector<Item>& items, T_Part& part) {
        addItems(items, part.files, [this](Decl& decl) { declareObjects(decl); });
    }
    void addUses(std::vector<Item>& items, std::vector<UseClause>& uses) {
        for (UseClause& use : uses) items.push_back({use.place, [this, &use]() { bindUse(use); }});
    }
    //! The declarative part of a subprogram or a process
    template <typename T_Part>
    void declarePart(T_Part& part) {
        std::vector<Item> items;
        addPart(items, part);
        addUses(items, part.uses);
        inOrder(items);
    }
    //! The declarative part of a block or a generate statement
    void declareLocal(LocalDecls& part, std::vector<Item> items = {}) {
        addPart(items, part);
        addFiles(items, part);
        addUses(items, part.uses);
        addItems(items, part.components, [this](ComponentDecl& comp) { declareComponent(comp); });
        inOrder(items);
    }

    void bindUse(const UseClause& use) {
        Region::Use out{nullptr, use.decl, nullptr, nullptr};
        // A package that is declared here, as an instance
        const DeclarationList& local = lookup(use.pkg);
        if (use.lib.empty() && local.size() == 1 && local[0]->cls == NameClass::PACKAGE) {
            out.regionp = local[0]->regionp;
        } else {
            out.regionp = packageRegionp(use.lib, use.pkg);
        }
        if (!out.regionp && use.lib.empty()) {  // `use library.package;`
            Region* const packagep = packageRegionp(use.pkg, use.decl);
            if (packagep) {
                out.regionp = packagep;
                out.unitp = packageDeclp(packagep);
                m_regionp->use(out);
                return;
            }
            // Entities of a library are named with the library
            if (m_entities.count(use.decl) || use.decl.empty()) return;
        }
        if (!out.regionp) {
            error(use.flp, "no package '" + use.pkg + "'");
            return;
        }
        if (!use.decl.empty()) {
            const DeclarationList& decls = out.regionp->declared(use.decl);
            if (decls.empty()) {
                error(use.flp, "package '" + use.pkg + "' declares no '" + use.decl + "'");
                return;
            }
            if (decls[0]->cls == NameClass::TYPE) out.typep = decls[0]->typep;
        }
        m_regionp->use(out);
    }
    void bindContexts(const std::vector<std::string>& names, std::set<std::string>& seen) {
        for (const std::string& name : names) {
            if (!seen.insert(name).second) continue;
            const auto it = m_contexts.find(name);
            if (it == m_contexts.end()) {
                // The IEEE library has two (16.8)
                static const std::map<std::string, std::vector<const char*>> standard
                    = {{"ieee_std_context", {"std_logic_1164", "numeric_std"}},
                       {"ieee_bit_context", {"numeric_bit"}}};
                const auto standardIt = standard.find(name);
                if (standardIt == standard.end()) {
                    error(nullptr, "no context '" + name + "'");
                    continue;
                }
                for (const char* const packagep : standardIt->second) {
                    m_regionp->use({m_all.standardp(packagep), "", nullptr, nullptr});
                }
                continue;
            }
            for (const UseClause& use : it->second->uses) bindUse(use);
            bindContexts(it->second->contextNames, seen);
        }
    }
    //! The region of a design unit around its own, with what its context clause makes visible
    template <typename T_Unit>
    Region* contextRegionp(T_Unit& unit) {
        Region* const regionp = m_all.newRegion("", nullptr);
        RegionScope scope{*this, regionp};
        std::set<std::string> seen;
        bindContexts(unit.contextNames, seen);
        for (UseClause& use : unit.uses) {
            if (!isWithin(unit, use.place)) bindUse(use);
        }
        return regionp;
    }
    template <typename T_Unit>
    static bool isWithin(const T_Unit& unit, const SourcePlace& place) {
        return place.sameUnit(unit.place.begin) && !place.isBefore(unit.place.begin);
    }
    template <typename T_Unit>
    void addInnerUses(std::vector<Item>& items, T_Unit& unit) {
        for (UseClause& use : unit.uses) {
            if (isWithin(unit, use.place)) {
                items.push_back({use.place, [this, &use]() { bindUse(use); }});
            }
        }
        // An instance of a package is only declared within an entity or an architecture
        for (PackageInstance& inst : m_library.packageInstances) {
            if (!isWithin(unit, inst.place.begin)) continue;
            items.push_back({inst.place.begin, [this, &inst]() {
                                 Declaration* const declp
                                     = m_all.newDecl(NameClass::PACKAGE, inst.name);
                                 declp->flp = inst.flp;
                                 declp->regionp = instantiate(inst);
                                 m_regionp->declare(declp);
                             }});
        }
    }

    //==================================================================
    // Interfaces and design units

    void declareGenerics(std::vector<GenericDecl>& generics, Declaration& decl) {
        for (GenericDecl& generic : generics) declareGeneric(generic, decl);
    }
    void declareGeneric(GenericDecl& generic, Declaration& decl) {
        Declaration::Formal out;
        if (generic.isType) {
            TypeDef* const defp = m_all.newType(TypeDef::GENERIC);
            defp->name = generic.names[0].first;
            defp->scope = m_regionp->name;
            defp->regionp = m_regionp;
            defp->flp = generic.flp;
            m_regionp->addType(defp);
            declare(NameClass::TYPE, defp->name, generic.flp, defp);
            out.name = defp->name;
            out.typep = defp;
            decl.generics.push_back(out);
            return;
        }
        if (generic.isSubprogram) {
            const std::string name = foldedName(generic.names[0].first);
            Declaration* const declp = m_all.newDecl(generic.spec->kind == SubprogramDecl::FUNCTION
                                                         ? NameClass::FUNCTION
                                                         : NameClass::PROCEDURE,
                                                     name);
            declp->flp = generic.flp;
            declareSpecification(*generic.spec, *declp, m_all.newRegion(name, m_regionp));
            declp->generic = true;
            m_regionp->declare(declp);
            out.name = name;
            out.typep = nullptr;
            out.hasDefault = !generic.defaultName.empty();
            decl.generics.push_back(out);
            return;
        }
        {
            Pending pending{m_regionp};
            for (const auto& name : generic.names) pending.add(name.first);
            out.typep = bindType(generic.type);
            if (generic.init) bindOr(generic.init, out.typep);
        }
        out.hasDefault = generic.init != nullptr;
        for (const auto& name : generic.names) {
            out.name = name.first;
            out.flp = generic.flp;
            decl.generics.push_back(out);
            declare(NameClass::CONSTANT, name.first, generic.flp, out.typep);
        }
    }
    void declarePorts(std::vector<PortDecl>& ports, Declaration& decl) {
        std::vector<Declaration*> signals;
        {
            Pending pending{m_regionp};
            for (PortDecl& port : ports) {
                for (const auto& name : port.names) pending.add(name.first);
                Declaration::Formal out;
                if (port.isView) {
                    const Declaration* const viewp = viewDeclp(port.viewMark);
                    out.typep = port.type.mark.empty() ? (viewp ? viewp->typep : nullptr)
                                                       : bindType(port.type);
                } else {
                    out.typep = bindType(port.type);
                }
                if (port.init) bindOr(port.init, out.typep);
                out.cls = FormalDecl::SIGNAL;
                out.mode = port.dir;
                out.hasDefault = port.init != nullptr;
                for (const auto& name : port.names) {
                    out.name = name.first;
                    out.flp = port.flp;
                    decl.formals.push_back(out);
                    Declaration* const signalp = m_all.newDecl(NameClass::SIGNAL, name.first);
                    signalp->flp = port.flp;
                    signalp->typep = out.typep;
                    signals.push_back(signalp);
                }
            }
        }
        for (const Declaration* const signalp : signals) add(signalp);
    }
    void declareComponent(ComponentDecl& component) {
        Declaration* const declp = m_all.newDecl(NameClass::COMPONENT, component.name);
        declp->flp = component.flp;
        {
            RegionScope scope{*this, component.name};
            declareGenerics(component.generics, *declp);
            declarePorts(component.ports, *declp);
        }
        m_regionp->declare(declp);
    }

    Region* declarePackage(PackageInfo& info) {
        if (info.started) return info.regionp;  // Null within a circle of packages
        info.started = true;
        if (info.instancep) {
            VL_RESTORER(m_regionp);
            m_regionp = contextRegionp(*info.instancep);
            return info.regionp = instantiate(*info.instancep);
        }
        PackageUnit& unit = *info.unitp;
        VL_RESTORER(m_regionp);
        m_options.clear();
        m_regionp = contextRegionp(unit);
        info.declp = declare(NameClass::PACKAGE, unit.name, unit.flp);
        info.regionp = m_all.newRegion(unit.name, m_regionp);
        info.declp->regionp = info.regionp;
        RegionScope scope{*this, info.regionp};
        declareGenerics(unit.generics, *info.declp);
        bindPackagePart(unit);
        return info.regionp;
    }
    void bindPackagePart(PackageUnit& unit) {
        std::vector<Item> items;
        addPart(items, unit);
        addFiles(items, unit);
        addItems(items, unit.components,
                 [this](ComponentDecl& component) { declareComponent(component); });
        addInnerUses(items, unit);
        inOrder(items);
    }
    void bindPackageBody(PackageUnit& unit) {
        const auto it = m_packages.find(unit.name);
        Region* const specp = it == m_packages.end() ? nullptr : declarePackage(it->second);
        if (!specp) return error(unit.flp, "no declaration of package '" + unit.name + "'");
        VL_RESTORER(m_regionp);
        m_regionp = specp;
        Region* const regionp = m_all.newRegion(unit.name, specp);
        regionp->extendsp = specp;
        m_regionp = regionp;
        std::set<std::string> seen;
        bindContexts(unit.contextNames, seen);
        for (UseClause& use : unit.uses) {
            if (!isWithin(unit, use.place)) bindUse(use);
        }
        bindPackagePart(unit);
    }

    //! The type in an instance that stands for one of the generic unit
    const TypeDef* substitute(const TypeDef* const typep, TypeMap& map) {
        if (!typep) return nullptr;
        const auto it = map.types.find(typep);
        if (it == map.types.end()) return typep;
        if (it->second) return it->second;
        TypeDef* const copyp = m_all.newType(typep->kind);  // A type that the unit declares
        it->second = copyp;
        *copyp = *typep;
        copyp->regionp = map.regionp;
        copyp->elementp = substitute(typep->elementp, map);
        for (const TypeDef*& indexp : copyp->indexes) indexp = substitute(indexp, map);
        for (auto& field : copyp->fields) field.second = substitute(field.second, map);
        return copyp;
    }
    void substitute(std::vector<Declaration::Formal>& formals, TypeMap& map) {
        for (Declaration::Formal& formal : formals) formal.typep = substitute(formal.typep, map);
    }
    //! The actual of a generic type: a type mark, maybe with a constraint, which is an expression
    //! in the tree
    const TypeDef* bindTypeActual(Expr& actual) {
        const bool constrained
            = (actual.kind == Expr::SLICE || actual.kind == Expr::INDEX) && actual.a;
        const Prefix prefix = attributePrefix(constrained ? *actual.a : actual);
        if (!prefix.isType) {
            error(actual.flp, "the actual of a generic type is no type");
            return nullptr;
        }
        actual.basep = prefix.typep;
        actual.role = Expr::ROLE_TYPE;
        if (!constrained || !prefix.typep) return prefix.typep;
        const std::vector<const TypeDef*>& indexes = prefix.typep->indexes;
        if (actual.kind == Expr::SLICE && indexes.size() == 1) {
            (void)bindRange(actual.b, actual.c, indexes[0]);
        } else if (actual.kind == Expr::INDEX && indexes.size() == actual.args.size()) {
            for (std::size_t i = 0; i < indexes.size(); ++i) {
                m_options.clear();
                (void)bindChoice(*actual.args[i], indexes[i]);
            }
        } else {
            error(actual.flp, typeName(prefix.typep) + " cannot be constrained like this");
        }
        return prefix.typep;
    }
    //! Bind the actuals of generics, and take the types among them
    void bindGenericMap(std::vector<PortAssoc>& map,
                        const std::vector<Declaration::Formal>& generics, TypeMap& types,
                        FileLine* const flp) {
        std::size_t position = 0;
        std::set<std::string> given;
        for (PortAssoc& assoc : map) {
            const Declaration::Formal* formalp = nullptr;
            if (assoc.formal.empty()) {
                if (position < generics.size()) formalp = &generics[position];
                ++position;
            } else {
                const std::string name = foldedName(assoc.formal);
                for (const Declaration::Formal& generic : generics) {
                    if (generic.name == name) formalp = &generic;
                }
            }
            if (!formalp) {
                error(assoc.flp ? assoc.flp : flp, "no generic '" + assoc.formal + "'");
                continue;
            }
            given.insert(formalp->name);
            if (!assoc.actual) continue;
            m_options.clear();
            if (formalp->typep && formalp->typep->kind == TypeDef::GENERIC) {
                types.types[formalp->typep] = bindTypeActual(*assoc.actual);
            } else if (!formalp->typep) {  // A subprogram; its profile is checked with the types
                const Denoted denoted = denote(*assoc.actual);
                if (denoted.decls.empty() && assoc.actual->kind != Expr::STRING_LIT) {
                    error(assoc.actual->flp, whyInvisible(assoc.actual->text));
                }
            } else {
                const TypeDef* const wantp = substitute(formalp->typep, types);
                if (assoc.formalPart) {
                    bindFormalPart(assoc, *formalp, wantp);
                } else {
                    bind(assoc.actual, wantp);
                }
            }
        }
    }

    Region* instantiate(PackageInstance& inst) {
        const bool standard = !inst.basePrefix.empty() && inst.basePrefix[0] == "ieee";
        if (standard) {
            if (Region* const regionp = m_all.newStandardp(inst.baseName, inst.name)) {
                for (PortAssoc& assoc : inst.genericAssociations) {
                    if (assoc.actual) bindStandardGeneric(*regionp, assoc);
                }
                return regionp;
            }
        }
        const auto it = m_packages.find(inst.baseName);
        Region* const templatep = it == m_packages.end() ? nullptr : declarePackage(it->second);
        if (!templatep || !it->second.declp) {
            error(inst.flp, "no generic package '" + inst.baseName + "'");
            return nullptr;
        }
        Region* const regionp = m_all.newRegion(inst.name, nullptr);
        TypeMap types;
        types.regionp = regionp;
        const std::vector<Declaration::Formal>& generics = it->second.declp->generics;
        bindGenericMap(inst.genericAssociations, generics, types, inst.flp);
        for (const TypeDef* const typep : templatep->types()) {
            if (types.types.count(typep)) continue;
            if (typep->kind == TypeDef::GENERIC) {
                error(inst.flp, "no actual for the generic type '" + typep->name + "'");
            }
            types.types[typep] = nullptr;
        }
        for (const TypeDef* const typep : templatep->types()) {
            const TypeDef* const copyp = substitute(typep, types);
            if (typep->kind != TypeDef::GENERIC) regionp->addType(copyp);
        }
        for (const TypeDef* const typep : templatep->aliased()) {
            if (const TypeDef* const copyp = substitute(typep, types)) regionp->addAliased(copyp);
        }
        for (const auto& entry : templatep->all()) {
            for (const Declaration* const declp : entry.second) {
                if (declp->implicit || templatep->isBorrowed(declp)) continue;
                Declaration* const copyp = m_all.newDecl(declp->cls, declp->name);
                *copyp = *declp;
                copyp->typep = substitute(declp->typep, types);
                substitute(copyp->formals, types);
                substitute(copyp->generics, types);
                regionp->declare(copyp);
            }
        }
        return regionp;
    }
    void bindStandardGeneric(Region& region, PortAssoc& assoc) {
        const TypeDef* typep = nullptr;
        for (const Declaration* const declp : region.declared(assoc.formal)) typep = declp->typep;
        if (typep) {
            bind(assoc.actual, typep);
        } else {
            unsupported(assoc.actual->flp, "generic '" + assoc.formal + "' of a standard package");
        }
    }

    EntityInfo* entityp(const std::string& name) {
        const auto it = m_entities.find(name);
        if (it == m_entities.end()) return nullptr;
        EntityInfo& info = it->second;
        if (info.regionp || info.busy) return &info;
        info.busy = true;
        EntityUnit& unit = *info.unitp;
        VL_RESTORER(m_regionp);
        m_options.clear();
        m_regionp = contextRegionp(unit);
        info.declp = declare(NameClass::NONE, unit.name, unit.flp);
        info.regionp = m_all.newRegion(unit.name, m_regionp);
        info.declp->regionp = info.regionp;
        RegionScope scope{*this, info.regionp};
        declareGenerics(unit.generics, *info.declp);
        std::vector<Item> items;
        addPart(items, unit);
        addFiles(items, unit);
        addItems(items, unit.components,
                 [this](ComponentDecl& component) { declareComponent(component); });
        // Ports come after the generics, and before the declarations
        declarePorts(unit.ports, *info.declp);
        addInnerUses(items, unit);
        inOrder(items);
        info.busy = false;
        return &info;
    }
    void bindArchitecture(Architecture& arch) {
        EntityInfo* const infop = entityp(arch.entityName);
        if (!infop || !infop->regionp) {
            return error(arch.flp, "no entity '" + arch.entityName + "'");
        }
        VL_RESTORER(m_regionp);
        m_regionp = infop->regionp;
        Region* const regionp = m_all.newRegion(arch.name, infop->regionp);
        m_regionp = regionp;
        Declaration* const declp = m_all.newDecl(NameClass::NONE, arch.name);
        declp->regionp = regionp;
        std::set<std::string> seen;
        bindContexts(arch.contextNames, seen);
        for (UseClause& use : arch.uses) {
            if (!isWithin(arch, use.place)) bindUse(use);
        }
        declareLabels(arch.stmts);
        std::vector<Item> items;
        addPart(items, arch);
        addFiles(items, arch);
        addItems(items, arch.components,
                 [this](ComponentDecl& component) { declareComponent(component); });
        addInnerUses(items, arch);
        inOrder(items);
        for (const std::unique_ptr<Concurrent>& stmtp : arch.stmts) bindConcurrent(*stmtp);
    }

    //==================================================================
    // Statements

    //! Labels are declared at the beginning of the region (12.1)
    void declareLabels(const std::vector<std::unique_ptr<Concurrent>>& stmts) {
        for (const std::unique_ptr<Concurrent>& stmtp : stmts) {
            if (!stmtp->label.empty()) declare(NameClass::LABEL, stmtp->label, stmtp->flp);
        }
    }
    void declareLabels(const std::vector<StmtP>& stmts) {
        for (const StmtP& stmtp : stmts) {
            if (!stmtp->label.empty()) declare(NameClass::LABEL, stmtp->label, stmtp->flp);
            declareLabels(stmtp->body);
            for (const auto& branch : stmtp->branches) declareLabels(branch.second);
            for (const auto& item : stmtp->caseItems) declareLabels(item.second);
        }
    }
    void bindBody(std::vector<StmtP>& body) {
        declareLabels(body);
        bindStatements(body);
    }
    void bindStatements(std::vector<StmtP>& body) {
        for (StmtP& stmtp : body) bindStatement(*stmtp);
    }

    void bindDelays(DelayClause& delays, const TypeDef* const typep) {
        bind(delays.reject, m_timep);
        for (Waveform& waveform : delays.waveforms) {
            bind(waveform.after, m_timep);
            for (auto& element : waveform.more) {
                bindOr(element.first, typep);
                bind(element.second, m_timep);
            }
        }
    }
    static bool isAggregate(const Expr& expr) {
        return expr.kind == Expr::AGG_OTHERS || expr.kind == Expr::AGG_POSITIONAL
               || expr.kind == Expr::AGG_NAMED;
    }
    //! The type of a target. That of an aggregate follows from the values that the statement
    //! assigns to it (10.5.2.1, 10.6.2.1).
    const TypeDef* bindTarget(const ExprP& targetp, const std::vector<const Expr*>& valueps) {
        if (!isAggregate(*targetp)) {
            bind(targetp, nullptr);
            checkTarget(*targetp);
            return targetp->basep;
        }
        m_options.clear();
        std::set<const TypeDef*> types;
        bool typed = false;
        for (const Expr* const valuep : valueps) {
            const Options& found = options(const_cast<Expr&>(*valuep));
            if (valuep->kind == Expr::UNAFFECTED) continue;
            if (found.any == Options::UNKNOWN) return nullptr;
            if (found.any != Options::NONE) continue;
            std::set<const TypeDef*> own;
            for (const Option& option : found.list) {
                if (option.typep->isComposite() && (!typed || types.count(option.typep))) {
                    own.insert(option.typep);
                }
            }
            types.swap(own);
            typed = true;
        }
        if (types.size() != 1) {
            error(targetp->flp, "the type of the target does not follow from the values");
            return nullptr;
        }
        bind(targetp, *types.begin());
        checkTarget(*targetp);
        return *types.begin();
    }
    //! A target is an object, or a part of one, or an aggregate of them
    void checkTarget(const Expr& target) {
        if (!target.basep) return;  // Reported already
        if (isAggregate(target)) {
            if (target.kind == Expr::AGG_OTHERS) checkTarget(*target.a);
            for (const ExprP& elementp : target.args) checkTarget(*elementp);
            return;
        }
        const Expr* rootp = &target;
        while (rootp->kind != Expr::EXTERNAL && rootp->a && !rootp->declp) rootp = rootp->a.get();
        if (rootp->kind == Expr::EXTERNAL || isDereference(target)) return;
        if (rootp->declp && rootp->declp->isObject()) return;
        error(target.flp, "a target is an object, not a "
                              + (rootp->declp ? rootp->declp->describe() : "value"));
    }
    //! Whether a name goes through a value of an access type
    static bool isDereference(const Expr& name) {
        for (const Expr* p = &name; p; p = p->a.get()) {
            if (p->a && p->a->basep && p->a->basep->kind == TypeDef::ACCESS) return true;
        }
        return false;
    }
    void bindSeverity(const ExprP& exprp, const ExprP& namep) {
        bind(exprp, m_severityp);
        bind(namep, m_severityp);
    }
    void bindProcedureCall(Expr& expr) {
        m_options.clear();
        std::vector<ExprP> none;
        const bool index = expr.kind == Expr::INDEX;
        const bool call = expr.kind == Expr::CALL;
        std::vector<ExprP>& actuals = index || call ? expr.args : none;
        Expr& name = index || (call && expr.a) ? *expr.a : expr;
        const DeclarationList decls = call && !expr.a ? lookup(expr.text) : denote(name).decls;
        if (decls.empty()) return error(expr.flp, whyInvisible(name.text));
        std::vector<const Declaration*> best;
        int cost = -1;
        bool unknown = false;
        for (const ExprP& actualp : actuals) {
            if (!isOpen(actualp)) unknown |= options(*actualp).any == Options::UNKNOWN;
        }
        for (const Declaration* const declp : decls) {
            if (declp->cls != NameClass::PROCEDURE) continue;
            const Match match
                = matchCall(*declp, actuals, call ? expr.formalNames : std::vector<std::string>{});
            if (!match.ok || (cost >= 0 && match.conversions > cost)) continue;
            if (match.conversions != cost) best.clear();
            cost = match.conversions;
            best.push_back(declp);
        }
        if (unknown) return;
        if (best.size() != 1) {
            std::string types;
            for (const ExprP& actualp : actuals) {
                types += (types.empty() ? "" : ", ") + typesOf(actualp.get());
            }
            std::string candidates;
            for (const Declaration* const declp : best) candidates += " " + declp->describe();
            return error(expr.flp, best.empty() ? "no procedure '" + name.text + "' for (" + types
                                                      + ") is visible here"
                                                : "ambiguous:" + candidates);
        }
        traceUse(name.flp, best[0]);
        expr.declp = name.declp = best[0];
        expr.role = Expr::ROLE_CALL;
        settleActuals(*best[0], actuals, call ? expr.formalNames : std::vector<std::string>{});
    }

    //! The values that one assignment with alternatives gives its target
    static void addAlternatives(const std::vector<StmtP>& body,
                                std::vector<const Expr*>& valueps) {
        for (const StmtP& stmtp : body) {
            if (stmtp->value) valueps.push_back(stmtp->value.get());
        }
    }
    void checkSelector(const Expr& expr) {
        const TypeDef* const typep = expr.basep;
        if (!typep || typep->isDiscrete() || typep->isString()) return;
        error(expr.flp, "a selector of " + typeName(typep)
                            + ", which is neither discrete nor an array of characters");
    }
    void bindStatement(Stmt& stmt) {
        VL_RESTORER_COPY(m_alternatives);
        if (stmt.alternatives) {
            for (const auto& branch : stmt.branches)
                addAlternatives(branch.second, m_alternatives);
            for (const auto& item : stmt.caseItems) addAlternatives(item.second, m_alternatives);
        }
        switch (stmt.kind) {
        case Stmt::ASSIGN:
        case Stmt::VAR_ASSIGN: {
            const TypeDef* const typep = bindTarget(
                stmt.target, m_alternatives.empty() ? std::vector<const Expr*>{stmt.value.get()}
                                                    : m_alternatives);
            bindOr(stmt.value, typep);
            bindDelays(stmt.delays, typep);
            break;
        }
        case Stmt::IF:
            for (auto& branch : stmt.branches) {
                bindCondition(branch.first);
                bindStatements(branch.second);
            }
            break;
        case Stmt::CASE: {
            bind(stmt.selector, nullptr);
            const TypeDef* const typep = stmt.selector->basep;
            checkSelector(*stmt.selector);
            for (auto& item : stmt.caseItems) {
                for (ExprP& choicep : item.first) {
                    m_options.clear();
                    if (typep) (void)bindChoice(*choicep, typep);
                }
                bindStatements(item.second);
            }
            break;
        }
        case Stmt::FOR: {
            RegionScope scope{*this, ""};
            const TypeDef* typep = nullptr;
            {
                Pending pending{m_regionp};
                pending.add(stmt.loopVar);
                typep = bindRange(stmt.b, stmt.c, nullptr);
            }
            declare(NameClass::CONSTANT, stmt.loopVar, stmt.flp, typep);
            bindStatements(stmt.body);
            break;
        }
        case Stmt::WHILE:
        case Stmt::LOOP:
            bindCondition(stmt.value);
            bindStatements(stmt.body);
            break;
        case Stmt::EXIT:
        case Stmt::NEXT: bindCondition(stmt.value); break;
        case Stmt::WAIT:
            for (ExprP& itemp : stmt.waitItems) bind(itemp, nullptr);
            bindCondition(stmt.value);
            bind(stmt.delay, m_timep);
            break;
        case Stmt::REPORT:
            bind(stmt.value, m_stringp);
            bindSeverity(stmt.severityExpr, stmt.severityName);
            break;
        case Stmt::ASSERT:
            bindCondition(stmt.value);
            bind(stmt.message, m_stringp);
            bindSeverity(stmt.severityExpr, stmt.severityName);
            break;
        case Stmt::RETURN: bindOr(stmt.value, m_returnp); break;
        case Stmt::CALL: bindProcedureCall(*stmt.value); break;
        }
    }

    //! `p(1).f => actual` and `f(p) => actual` in a map (6.5.7.1)
    void bindFormalPart(PortAssoc& assoc, const Declaration::Formal& formal,
                        const TypeDef* const typep) {
        {
            // Its names other than the formal are those of this place
            RegionScope scope{*this, ""};
            declare(NameClass::SIGNAL, formal.name, formal.flp, typep);
            m_options.clear();
            settle(*assoc.formalPart, nullptr);
        }
        const TypeDef* const partp = assoc.formalPart->basep;
        bindOr(assoc.actual, partp);
        bindOr(assoc.partDefault, partp);
    }
    void bindPortMap(std::vector<PortAssoc>& map, const std::vector<Declaration::Formal>& ports,
                     TypeMap& types) {
        std::size_t position = 0;
        for (PortAssoc& assoc : map) {
            const Declaration::Formal* formalp = nullptr;
            const auto find = [&](const std::string& name) {
                for (const Declaration::Formal& port : ports) {
                    if (port.name == name) formalp = &port;
                }
            };
            if (assoc.formal.empty()) {
                if (position < ports.size()) formalp = &ports[position];
                ++position;
            } else {
                find(assoc.formal);
            }
            // A conversion function: `f(port) => actual`
            if (!formalp && assoc.formalPart && assoc.formalPart->kind == Expr::INDEX
                && assoc.formalPart->args.size() == 1) {
                bindFormalConversion(assoc, *assoc.formalPart, ports, types);
                continue;
            }
            if (!formalp) {
                error(assoc.flp, "no port '" + assoc.formal + "'");
                continue;
            }
            const TypeDef* const typep = substitute(formalp->typep, types);
            if (assoc.formalConversionName) {
                const std::vector<std::string> names = selected(*assoc.formalConversionName);
                const TypeDef* const markp = typeOfMark(names, assoc.formalConversionName->flp);
                if (assoc.formalPart) {
                    const ExprP actualp = std::move(assoc.actual);
                    bindFormalPart(assoc, *formalp, typep);
                    assoc.actual = std::move(const_cast<ExprP&>(actualp));
                    if (markp) checkConversion(*assoc.formalPart, *markp, assoc.formalPart->basep);
                } else if (markp && !isCloselyRelated(markp, typep)) {
                    error(assoc.flp,
                          "no conversion from " + typeName(typep) + " to " + typeName(markp));
                }
                if (assoc.actual) bindOr(assoc.actual, markp);
                continue;
            }
            if (assoc.formalPart) {
                bindFormalPart(assoc, *formalp, typep);
            } else {
                bindOr(assoc.actual, typep);
                bindOr(assoc.partDefault, typep);
            }
        }
    }
    void bindFormalConversion(PortAssoc& assoc, Expr& expr,
                              const std::vector<Declaration::Formal>& ports, TypeMap& types) {
        const Expr* rootp = expr.args[0].get();
        while (rootp->a) rootp = rootp->a.get();
        for (const Declaration::Formal& port : ports) {
            if (port.name != rootp->text) continue;
            {
                RegionScope scope{*this, ""};
                declare(NameClass::SIGNAL, port.name, port.flp, substitute(port.typep, types));
                m_options.clear();
                settle(expr, nullptr);
            }
            bindOr(assoc.actual, expr.basep);
            return;
        }
        error(assoc.flp, "no port '" + rootp->text + "'");
    }
    static std::vector<std::string> selected(const Expr& expr) {
        if (expr.kind == Expr::SELECTED) return joined(selected(*expr.a), expr.text);
        return {expr.text};
    }

    void bindInstance(Concurrent& stmt) {
        const Declaration* unitp = nullptr;
        if (!stmt.entityInstantiation && !stmt.configurationInstantiation) {
            const Denoted denoted = denote(joined(stmt.instancePrefix, stmt.instanceName));
            for (const Declaration* const declp : denoted.decls) {
                if (declp->cls == NameClass::COMPONENT) unitp = declp;
            }
            if (!unitp) {
                error(stmt.flp, "no component '" + stmt.instanceName + "' is visible here");
            }
        }
        if (!unitp) {
            std::string name = stmt.instanceName;
            if (stmt.configurationInstantiation) {
                for (const ConfigurationUnit& unit : m_library.configurations) {
                    if (unit.name == name) name = unit.entityName;
                }
            }
            const EntityInfo* const infop = entityp(name);
            if (infop) unitp = infop->declp;
        }
        TypeMap types;
        if (unitp) {
            bindGenericMap(stmt.genericAssociations, unitp->generics, types, stmt.flp);
            bindPortMap(stmt.associations, unitp->formals, types);
            return;
        }
        // A Verilog module, whose ports have no VHDL type
        for (std::vector<PortAssoc>* const mapp :
             {&stmt.genericAssociations, &stmt.associations}) {
            for (PortAssoc& assoc : *mapp) bind(assoc.actual, nullptr);
        }
    }

    void bindConcurrent(Concurrent& stmt) {
        const auto bindBodyOf = [this](std::vector<std::unique_ptr<Concurrent>>& body) {
            for (const std::unique_ptr<Concurrent>& stmtp : body) bindConcurrent(*stmtp);
        };
        switch (stmt.kind) {
        case Concurrent::ASSIGN: {
            const TypeDef* const typep = bindTarget(stmt.target, {stmt.value.get()});
            bindOr(stmt.value, typep);
            bindDelays(stmt.delays, typep);
            break;
        }
        case Concurrent::COND_ASSIGN: {
            std::vector<const Expr*> valueps;
            for (auto& alternative : stmt.alternatives) valueps.push_back(alternative.first.get());
            const TypeDef* const typep = bindTarget(stmt.target, valueps);
            for (auto& alternative : stmt.alternatives) {
                bindOr(alternative.first, typep);
                bindCondition(alternative.second);
            }
            bindDelays(stmt.delays, typep);
            break;
        }
        case Concurrent::SEL_ASSIGN: {
            bind(stmt.selector, nullptr);
            checkSelector(*stmt.selector);
            std::vector<const Expr*> valueps;
            for (auto& choice : stmt.choices) valueps.push_back(choice.second.get());
            const TypeDef* const typep = bindTarget(stmt.target, valueps);
            for (auto& choice : stmt.choices) {
                for (ExprP& choicep : choice.first) {
                    m_options.clear();
                    if (stmt.selector->basep) (void)bindChoice(*choicep, stmt.selector->basep);
                }
                bindOr(choice.second, typep);
            }
            bindDelays(stmt.delays, typep);
            break;
        }
        case Concurrent::PROCESS: {
            Process& process = *stmt.process;
            for (ExprP& namep : process.sensitivityNames) bind(namep, nullptr);
            for (ExprP& namep : process.sensitivityElems) bind(namep, nullptr);
            RegionScope scope{*this, stmt.label};
            declareLabels(process.body);
            declarePart(process);
            bindStatements(process.body);
            break;
        }
        case Concurrent::GEN_FOR: {
            RegionScope scope{*this, stmt.label};
            const TypeDef* typep = nullptr;
            {
                Pending pending{m_regionp};
                pending.add(stmt.loopVar);
                typep = bindRange(stmt.lo, stmt.hi, nullptr);
            }
            declare(NameClass::CONSTANT, stmt.loopVar, stmt.flp, typep);
            declareLabels(stmt.body);
            declareLocal(stmt);
            bindBodyOf(stmt.body);
            break;
        }
        case Concurrent::GEN_IF:
            for (GenBranch& branch : stmt.branches) {
                bindCondition(branch.cond);
                RegionScope scope{*this, stmt.label};
                declareLabels(branch.stmts);
                declareLocal(branch);
                bindBodyOf(branch.stmts);
            }
            break;
        case Concurrent::BLOCK: {
            Declaration decl{NameClass::LABEL, stmt.label};
            RegionScope scope{*this, stmt.label};
            Region* const innerp = m_regionp;
            TypeMap types;
            declareGenerics(stmt.generics, decl);
            {  // The actuals are outside
                RegionScope outer{*this, innerp->parentp};
                bindGenericMap(stmt.genericAssociations, decl.generics, types, stmt.flp);
            }
            declarePorts(stmt.ports, decl);
            {
                RegionScope outer{*this, innerp->parentp};
                bindPortMap(stmt.associations, decl.formals, types);
            }
            declareLabels(stmt.body);
            declareLocal(stmt);
            bindBodyOf(stmt.body);
            break;
        }
        case Concurrent::INSTANCE: bindInstance(stmt); break;
        case Concurrent::ASSERT:
            bindCondition(stmt.target);
            bind(stmt.value, m_stringp);
            bindSeverity(stmt.severityExpr, stmt.severityName);
            break;
        case Concurrent::CALL: bindProcedureCall(*stmt.value); break;
        }
    }

public:
    Binder(DesignLibrary& library, Declarations& all)
        : m_library{library}
        , m_all{all} {
        for (ContextUnit& context : library.contexts) m_contexts[context.name] = &context;
        for (EntityUnit& unit : library.entities) m_entities[unit.name].unitp = &unit;
        for (PackageUnit& unit : library.packages) {
            if (!unit.isBody) m_packages[unit.name].unitp = &unit;
        }
        for (PackageInstance& inst : library.packageInstances) {
            const bool inner
                = std::any_of(library.entities.begin(), library.entities.end(),
                              [&](const auto& u) { return isWithin(u, inst.place.begin); })
                  || std::any_of(library.archs.begin(), library.archs.end(),
                                 [&](const auto& u) { return isWithin(u, inst.place.begin); });
            if (!inner) m_packages[inst.name].instancep = &inst;
        }
    }
    void bindAll() {
        for (auto& entry : m_packages) (void)declarePackage(entry.second);
        for (PackageUnit& unit : m_library.packages) {
            if (unit.isBody) bindPackageBody(unit);
        }
        for (EntityUnit& unit : m_library.entities) {
            const EntityInfo* const infop = entityp(unit.name);
            if (infop->unitp != &unit || !infop->regionp) continue;
            VL_RESTORER(m_regionp);
            m_regionp = m_all.newRegion("", infop->regionp);
            for (const std::unique_ptr<Concurrent>& stmtp : unit.stmts) bindConcurrent(*stmtp);
        }
        for (Architecture& arch : m_library.archs) bindArchitecture(arch);
        UINFO(1, "BIND count " << m_bound << " expressions bound, " << m_unknown << " unknown, "
                               << m_reported.size() << " messages");
    }
};

}  // namespace

void Declarations::difference(const char* kindp, FileLine* const flp,
                              const std::string& text) const {
    const std::string line = flp->ascii() + ": " + text;
    if (differences.insert(line).second) UINFO(1, "BIND differs in " << kindp << " " << line);
}

void reportComparison(const DesignLibrary& library) {
    if (!library.declarations->traced) return;
    std::string text;
    for (const auto& entry : library.declarations->compared) {
        text += " " + entry.first + " " + std::to_string(entry.second);
    }
    UINFO(1, "BIND count compared:" << text);
}

void bindDesign(DesignLibrary& library) {
    library.declarations = std::make_shared<Declarations>();
    library.declarations->traced = debug() >= 1;
    Binder{library, *library.declarations}.bindAll();
}

}  // namespace vhdlnative
