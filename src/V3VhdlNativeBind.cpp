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

#include "V3VhdlNativeStd.h"

VL_DEFINE_DEBUG_FUNCTIONS;

namespace vhdlnative {

std::string foldedName(const std::string& name) {
    return !name.empty() && name[0] == '\\' ? name : VString::downcase(name);
}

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
    std::map<const Declaration*, const Declaration*> decls;  // Generic subprograms and copies
    Region* regionp = nullptr;  // Of the instance, which declares the copies
};

bool isOperatorName(const std::string& name) {
    // Those that are words are reserved, so nothing else has their names
    static const std::unordered_set<std::string> s_words{
        "abs", "and", "mod", "nand", "nor", "not", "or",   "rem",
        "rol", "ror", "sla", "sll",  "sra", "srl", "xnor", "xor"};
    return s_words.count(name)
           || (!std::isalpha(static_cast<unsigned char>(name[0])) && name[0] != '\''
               && name[0] != '\\');
}

class Binder final {
    DesignLibrary& m_library;  // The parsed design
    Declarations& m_all;  // What is made for it
    Metavalues& m_values;  // Gets each value that an object or a result gets
    Region* m_regionp = nullptr;  // The innermost one
    ContextClause* m_unitp = nullptr;  // The design unit being bound
    const Declaration* m_functionp = nullptr;  // The one around a statement
    std::vector<const Expr*> m_alternatives;  // Values of the assignment around a statement
    // Of the complete expression at hand. Whatever binds another one has a VL_RESTORER_CLEAR of
    // this, also when that happens in the middle of an expression, so a reference to an element
    // is valid until the end of its own expression. Never clear it otherwise.
    std::unordered_map<const Expr*, Options> m_options;
    std::unordered_set<std::string> m_reported;  // Messages with their place, each only once
    // Array objects that have the index range of another one, null for one of their own
    std::unordered_map<const Declaration*, const Declaration*> m_rangeOf;
    // Parameters of loops over the index range of an object
    std::unordered_map<const Declaration*, const Declaration*> m_placeLoops;
    // Values that follow from such a range, unless they were taken as places in the same range
    std::unordered_map<const Expr*, std::pair<const Declaration*, FileLine*>> m_places;
    std::size_t m_bound = 0;  // Expressions with a type
    std::size_t m_unknown = 0;  // Without one, after a message

    struct EntityInfo final {
        EntityUnit* unitp = nullptr;
        Declaration* declp = nullptr;
        bool started = false;
    };
    std::map<std::string, EntityInfo> m_entities;
    struct PackageInfo final {
        PackageUnit* unitp = nullptr;
        PackageInstance* instancep = nullptr;
        Declaration* declp = nullptr;
        bool started = false;
    };
    std::map<std::string, PackageInfo> m_packages;
    struct OpenSubprogram final {
        SubprogramDecl& subp;
        const Region* regionp;
        bool inDefault;  // Binding its formals
    };
    std::vector<OpenSubprogram> m_subprograms;  // Those around what is being bound
    std::map<const Declaration*, Region*> m_componentRegionps;  // Their generics and ports
    std::map<std::string, ContextUnit*> m_contexts;
    std::map<const ContextUnit*, const Region*> m_contextRegions;  // Null while it is being made
    // The units of the design. Their files do not tell in which library they are, so they are in
    // every library.
    Region* const m_unitsp = m_all.newRegion("work", nullptr);
    std::map<std::string, const Declaration*> m_libraries;  // As they are used

    const TypeDef* const m_booleanp = m_all.predefinedp("boolean");
    const TypeDef* const m_integerp = m_all.predefinedp("integer");
    const TypeDef* const m_stringp = m_all.predefinedp("string");
    const TypeDef* const m_timep = m_all.predefinedp("time");
    const TypeDef* const m_severityp = m_all.predefinedp("severity_level");
    const TypeDef* const m_fileModep = m_all.predefinedp("file_open_kind");
    const TypeDef* const m_universalIntegerp = m_all.universalIntegerp();
    const TypeDef* const m_universalRealp = m_all.universalRealp();

    //==================================================================
    // Messages

    void error(FileLine* const flp, const std::string& text) {
        if (m_reported.insert(flp->ascii() + text).second) flp->v3error("VHDL: " + text + ".");
    }
    void warnConversion(FileLine* const flp, const TypeDef& from, const TypeDef& to) {
        const std::string text = "implicit conversion of the result of an operation from "
                                 + typeName(&from) + " to " + typeName(&to)
                                 + ". The standard only allows it for literals and attributes"
                                   " (IEEE 1076-2008 9.3.6)";
        if (m_reported.insert(flp->ascii() + text).second) {
            flp->v3warn(NONSTD, "VHDL: " + text + ".");
        }
    }
    //! For a comparison with the cross references of GHDL
    void traceUse(FileLine* const flp, const Declaration* const declp, const bool infix = false) {
        const Declaration* const targetp = declp->targetp();
        for (const OpenSubprogram& open : m_subprograms) {
            const Region* scopep = targetp->inp;
            while (scopep && scopep != open.regionp) scopep = scopep->parentp;
            if (scopep) continue;  // Its own
            open.subp.named.insert(targetp);
            if (open.inDefault) open.subp.defaultNamed.insert(targetp);
        }
        FileLine* const declFlp = (targetp->name == declp->name ? targetp : declp)->flp;
        UINFO(2, "BIND " << (infix ? "operator " : "use ") << flp->ascii() << " " << declp->name
                         << " " << (declFlp ? declFlp->ascii() : "standard"));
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

    //! A design unit. It may be bound because of a name in the middle of another one.
    class UnitScope final {
        Binder& m_binder;  // Its state is that of the unit
        const RegionScope m_region;  // Names are looked up in the unit
        ContextClause* m_unitp;  // The rest of the state of the other unit
        const Declaration* m_functionp = nullptr;  // See Binder::m_functionp
        std::vector<const Expr*> m_alternatives;

        void swap() {
            std::swap(m_unitp, m_binder.m_unitp);
            std::swap(m_functionp, m_binder.m_functionp);
            m_alternatives.swap(m_binder.m_alternatives);
        }

    public:
        UnitScope(Binder& binder, Region* const regionp, ContextClause& unit)
            : m_binder{binder}
            , m_region{binder, regionp}
            , m_unitp{&unit} {
            swap();
        }
        ~UnitScope() { swap(); }
        VL_UNCOPYABLE(UnitScope);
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
            m_regionp->visible.erase(name);
        }
        ~Pending() {
            for (const std::string& name : m_names) {
                m_regionp->pending.erase(name);
                m_regionp->visible.erase(name);
            }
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
        ProfileSet explicits;
        for (const Declaration* const declp : list) {
            if (!declp->implicit) explicits.add(declp);
        }
        DeclarationList out;
        for (const Declaration* const declp : list) {
            if (!declp->implicit || !explicits.contains(declp)) out.push_back(declp);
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
        if (regionp->parentp && regionp->uses.empty() && regionp->libraries.empty() && !pending
            && regionp->declared(name).empty()) {
            return lookup(regionp->parentp, name);
        }
        DeclarationList out;
        ProfileSet hiding;  // Those in `out`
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
                if (!complete && !hiding.contains(declp)) out.push_back(declp);
            }
            for (std::size_t i = inner; i < out.size(); ++i) hiding.add(out[i]);
            if (scopep->pending.count(name)) complete = true;
        }
        for (Region* scopep = regionp; scopep; scopep = scopep->parentp) {
            if (scopep->pending.count(name)) complete = true;
        }
        if (!complete) {
            if (out.empty() && isLibrary(regionp, name)) {
                out.push_back(libraryDeclp(name));
            } else {
                // Something that is declared here hides what is visible by use
                const bool direct = !out.empty();
                for (const Declaration* const declp : used(regionp, name)) {
                    if (!direct || (declp->isOverloadable() && !hiding.contains(declp))) {
                        out.push_back(declp);
                    }
                }
            }
        }
        return regionp->visible[name] = std::move(out);
    }
    //! Whether a library clause of the unit or its primary unit declares a name (13.2)
    static bool isLibrary(const Region* const regionp, const std::string& name) {
        if (name == "std" || name == "work") return true;
        for (const Region* scopep = regionp; scopep; scopep = scopep->parentp) {
            const std::vector<std::string>& libraries = scopep->libraries;
            if (std::find(libraries.begin(), libraries.end(), name) != libraries.end()) {
                return true;
            }
        }
        return false;
    }
    const Declaration* libraryDeclp(const std::string& name) {
        const Declaration*& declp = m_libraries[name];
        if (!declp) declp = m_all.newDecl(NameClass::LIBRARY, name);
        return declp;
    }
    //! The declarations that use clauses make visible, before those that are declared around the
    //! place hide any (12.4)
    const DeclarationList& used(Region* regionp, const std::string& name) {
        while (regionp->uses.empty() && regionp->parentp) regionp = regionp->parentp;
        const auto it = regionp->used.find(name);
        if (it != regionp->used.end()) return it->second;
        DeclarationList out;
        std::unordered_set<const Declaration*> targets;
        const auto add = [&](const Declaration* const declp) {
            // The same thing by two ways is one
            if (targets.insert(declp->targetp()).second) out.push_back(declp);
        };
        const auto addRegion = [&](Region* const packagep) {
            for (const Declaration* const declp : unhidden(packagep->declared(name))) add(declp);
        };
        for (const Region* scopep = regionp; scopep; scopep = scopep->parentp) {
            for (const Region::Use& use : scopep->uses) {
                if (!use.library.empty()) {
                    if (const Declaration* const unitp = unitDeclp(use.library, name)) add(unitp);
                } else if (use.unitp) {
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
        if (out.size() > 1 && std::any_of(out.begin(), out.end(), [](const auto* p) {
                return !p->isOverloadable();
            })) {
            out.clear();  // They hide each other
        }
        return regionp->used[name] = unhidden(out);
    }
    //! Why a name denotes nothing
    std::string whyInvisible(const std::string& name) {
        for (const Region* scopep = m_regionp; scopep; scopep = scopep->parentp) {
            if (scopep->pending.count(name)) {
                return "'" + name + "' is not visible within its own declaration";
            }
            if (scopep->later.count(name)) {
                return "'" + name + "' is used before its declaration (IEEE 1076-2008 12.3)";
            }
        }
        const std::size_t tick = name.find('\'');
        if (tick != std::string::npos && name.back() != '\'') {  // Of an attribute specification
            const std::string attribute = "attribute '" + name.substr(tick + 1) + "'";
            return tick ? "'" + name.substr(0, tick) + "' has no " + attribute
                              + " (IEEE 1076-2008 8.6)"
                        : "unknown " + attribute;
        }
        std::string packages;
        for (const Region* scopep = m_regionp; scopep; scopep = scopep->parentp) {
            for (const Region::Use& use : scopep->uses) {
                if (!use.regionp || (!use.name.empty() && use.name != name)) continue;
                if (use.regionp->declared(name).empty()) continue;
                if (packages.find("'" + use.regionp->name + "'") != std::string::npos) continue;
                packages += (packages.empty() ? "'" : " and '") + use.regionp->name + "'";
            }
        }
        if (!packages.empty()) {
            if (StdPackageTable::findPackage("standard")->find(name))
                packages += " and 'standard'";
            return "'" + name + "' is not visible, because the packages " + packages
                   + " both declare it (IEEE 1076-2008 12.4)";
        }
        // The package that a use clause is missing for, unless there are several
        const char* unusedp = nullptr;
        for (const char* const packagep :
             {"std_logic_1164", "numeric_std", "math_real", "textio", "env", "fixed_pkg"}) {
            if (!StdPackageTable::findPackage(packagep)->find(name)) continue;
            if (unusedp) return "unknown identifier '" + name + "'";
            unusedp = packagep;
        }
        if (!unusedp) return "unknown identifier '" + name + "'";
        return "'" + name + "' is not visible; a use clause for package '" + unusedp
               + "' is required in this design unit (IEEE 1076-2008 12.4)";
    }
    std::string whyInvisible(const std::vector<std::string>& names) {
        if (names.size() == 1 || lookup(names[0]).empty()) return whyInvisible(names[0]);
        return "unknown identifier '" + dotted(names) + "'";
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
    //! A design unit by its name in a library, or null
    const Declaration* unitDeclp(const std::string& library, const std::string& name) {
        if (library == "ieee" || library == "std") {
            const StdPackageTable* const tablep = StdPackageTable::findPackage(name);
            if (tablep && library == tablep->library) return packageDeclp(m_all.standardp(name));
        }
        const DeclarationList& decls = m_unitsp->declared(name);
        return decls.empty() ? nullptr : decls[0];
    }
    //! The declarations within what a name denotes, or null. A package that is not bound yet is
    //! bound now.
    Region* regionOf(const Declaration* const declp) {
        if (declp->cls != NameClass::PACKAGE) return declp->regionp;
        const auto it = m_packages.find(declp->name);
        if (it == m_packages.end() || it->second.declp != declp) return declp->regionp;
        m_unitp->neededPackages.insert(declp->name);
        return declarePackage(it->second);
    }
    bool isAround(const Region* const regionp) const {
        for (const Region* scopep = m_regionp; scopep; scopep = scopep->parentp) {
            if (scopep == regionp) return true;
        }
        return false;
    }

    //! The things that a chain of names denotes; none of both if nothing is found
    Denoted denote(const std::vector<std::string>& names) {
        Denoted out;
        for (std::size_t i = 0; i < names.size(); ++i)
            out = i ? select(out, names[i], names[i - 1]) : denoteRoot(names[0]);
        return out;
    }
    //! A construct around this place, by its name
    Region* enclosing(const std::string& name) {
        for (Region* scopep = m_regionp; scopep && !name.empty(); scopep = scopep->parentp) {
            if (scopep->name == name) return scopep;
        }
        return nullptr;
    }
    Denoted denoteRoot(const std::string& name) {
        Denoted out;
        out.decls = lookup(name);
        if (out.decls.size() == 1) {
            out.library = out.decls[0]->cls == NameClass::LIBRARY;
            out.regionp = regionOf(out.decls[0]);
        } else if (out.decls.empty()) {
            out.regionp = enclosing(name);
        }
        return out;
    }
    Denoted select(const Denoted& prefix, const std::string& name, const std::string& prefixName) {
        Denoted out;
        if (prefix.library) {
            if (const Declaration* const unitp = unitDeclp(prefixName, name)) {
                out.regionp = regionOf(unitp);
                out.decls.push_back(unitp);
            }
            return out;
        }
        Region* regionp = prefix.regionp;
        if (regionp && !prefix.decls.empty() && !prefix.decls[0]->generics.empty()
            && prefix.decls[0]->cls == NameClass::PACKAGE && !isAround(regionp)) {
            return out;  // Only an instance of a generic package has declarations
        }
        if (!regionp) regionp = enclosing(prefixName);
        for (; regionp; regionp = regionp->extendsp) {
            for (const Declaration* const declp : unhidden(regionp->declared(name))) {
                if (std::none_of(out.decls.begin(), out.decls.end(),
                                 [&](const auto* p) { return p->isHomograph(*declp); })) {
                    out.decls.push_back(declp);
                }
            }
        }
        if (out.decls.size() == 1) out.regionp = regionOf(out.decls[0]);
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

    //! The type or subtype that a type mark denotes, or null after a message
    const Declaration* findMark(const std::vector<std::string>& names, FileLine* const flp) {
        const Denoted denoted = denote(names);
        if (denoted.decls.empty()) {
            error(flp, whyInvisible(names));
            return nullptr;
        }
        const Declaration* const declp = denoted.decls[0];
        traceUse(flp, declp);
        if (declp->cls != NameClass::TYPE) {
            error(flp, "'" + dotted(names) + "' is not a type");
            return nullptr;
        }
        return declp;
    }
    static const TypeDef* baseOf(const Declaration* const markp) {
        return markp ? markp->typep : nullptr;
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
    //! More than all conversions of an expression that the standard allows. Other simulators also
    //! convert the result of an operation, as in `r := 2.0 * 3`. That may only decide where
    //! nothing else is possible.
    static constexpr int NOT_CONVERTIBLE = 100000;
    static int fits(const Option& option, const TypeDef* const wantp) {
        if (!option.typep || option.typep == wantp) return option.conversions;
        const bool converts
            = (option.typep->kind == TypeDef::UNIVERSAL_INTEGER && wantp->kind == TypeDef::INTEGER)
              || (option.typep->kind == TypeDef::UNIVERSAL_REAL && wantp->kind == TypeDef::REAL);
        if (!converts) return -1;
        return option.conversions + (option.convertible ? 1 : NOT_CONVERTIBLE);
    }
    //! Without a conversion that only other simulators do
    static bool fitsStrictly(const Options& options, const TypeDef* const wantp) {
        const int cost = fits(options, wantp);
        return cost >= 0 && cost < NOT_CONVERTIBLE;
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
            // `-(2.0 * 3)` can also be converted after the last operation, which is preferred
            if (option.conversions >= NOT_CONVERTIBLE) ++option.conversions;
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
    DeclarationList operatorDecls(const Expr& expr, Expr& left) {
        if (!expr.prefix.empty()) return denote(joined(expr.prefix, expr.text)).decls;
        return expr.implied ? predefined(expr.text, options(left)) : lookup(expr.text);
    }
    //! The operations that come with the types of an operand, visible or not
    static DeclarationList predefined(const std::string& op, const Options& operand) {
        DeclarationList out;
        std::set<const TypeDef*> done;
        for (const Option& option : operand.list) {
            const TypeDef* const typep = option.typep;
            if (!typep || !typep->regionp || !done.insert(typep).second) continue;
            const DeclarationList& decls = typep->regionp->declared(op);
            const auto add = [&](const bool implicit) {
                for (const Declaration* const declp : decls) {
                    const std::vector<Declaration::Formal>& formals = declp->formals;
                    if (declp->standard && declp->implicit == implicit
                        && std::all_of(formals.begin(), formals.end(), [&](const auto& formal) {
                               return formal.typep == typep;
                           })) {
                        out.push_back(declp);
                    }
                }
            };
            const std::size_t before = out.size();
            add(true);
            // Only a function of the package itself, such as "or" of std_logic_1164
            if (out.size() == before) add(false);
        }
        return out;
    }
    //! The type of a selector follows from the selector itself and from what one can be (10.9).
    //! Null after a message.
    const TypeDef* selectorTypep(Expr& expr) {
        const Options& found = options(expr);
        if (found.any == Options::UNKNOWN) return nullptr;
        const TypeDef* typep = nullptr;
        int cost = -1;
        bool ambiguous = false;
        for (const Option& option : found.list) {
            if (!option.typep->isDiscrete() && !option.typep->isString()) continue;
            if (cost >= 0 && option.conversions > cost) continue;
            ambiguous = option.conversions == cost && option.typep != typep;
            cost = option.conversions;
            typep = option.typep;
        }
        if (typep && !ambiguous) return typep;
        error(expr.flp, ambiguous
                            ? "ambiguous selector: " + typesOf(&expr)
                            : "a selector of " + typesOf(&expr)
                                  + ", which is neither discrete nor an array of characters");
        return nullptr;
    }
    Options operatorOptions(Expr& expr) {
        // The parser makes comparisons with the selector for the choices
        const bool comparison = expr.implied && expr.text != "or" && expr.text != "and";
        if (comparison) {
            const TypeDef* const typep = selectorTypep(*expr.a);
            if (!typep) return Options::unknown();
            // The predefined one for this type; then the choice cannot make it another one
            const DeclarationList decls = predefined(expr.text, one(typep));
            if (decls.empty()) {
                error(expr.flp, "no '" + expr.text + "' for a selector of " + typeName(typep));
                return Options::unknown();
            }
            Options out = one(decls[0]->typep, decls[0]);
            out.list[0].role = Expr::ROLE_CALL;
            return out;
        }
        std::vector<ExprP> operands;
        // Lend the operands to the call
        operands.push_back(std::move(expr.a));
        if (expr.b) operands.push_back(std::move(expr.b));
        const DeclarationList decls = operatorDecls(expr, *operands[0]);
        Options out = callOptions(expr.flp, expr.text, decls, operands, {});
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

    //! Write the name of a type, also an expanded one, as the declaration that it denotes
    void nameType(Expr& expr, const Declaration& mark) {
        traceUse(expr.flp, &mark);
        expr.kind = Expr::NAME;
        expr.role = Expr::ROLE_TYPE;
        expr.declp = &mark;
        expr.basep = mark.typep;
        expr.text = mark.name;
        expr.a.reset();
    }
    //! The type of the prefix of an attribute, and whether the prefix is that type itself
    struct Prefix final {
        const TypeDef* typep = nullptr;  // Of an access value, what it designates
        const TypeDef* accessp = nullptr;  // Type of the access value itself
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
                nameType(expr, *declp);
                out.typep = declp->typep;
                out.isType = true;
                return out;
            }
            if (!declp->isObject() && declp->cls != NameClass::FUNCTION) {
                error(expr.flp, "'" + expr.text
                                    + "' has no such attribute, as it is no object, type or "
                                      "function (IEEE 1076-2008 16.2)");
                return out;
            }
        }
        settle(expr, nullptr);
        out.typep = expr.basep;
        if (out.typep && out.typep->kind == TypeDef::ACCESS) {
            out.accessp = out.typep;
            out.typep = out.typep->elementp;
        }
        return out;
    }

    //! The value of a bound expression of an integer type, if literals and constants make it
    static bool staticInteger(const Expr& expr, int64_t& out) {
        static constexpr int64_t LIMIT = int64_t{1} << 31;
        int64_t a = 0;
        int64_t b = 0;
        const bool predefined = expr.declp && expr.declp->ofTypep;
        switch (expr.kind) {
        case Expr::INT_LIT: out = expr.intValue; break;
        case Expr::PAREN:
        case Expr::QUAL: return staticInteger(*expr.a, out);
        case Expr::NAME:
        case Expr::SELECTED: {
            const Declaration* const declp = expr.declp ? expr.declp->targetp() : nullptr;
            if (!declp || declp->cls != NameClass::CONSTANT || !declp->initp) return false;
            return staticInteger(*declp->initp, out);
        }
        case Expr::ATTR: {
            if (expr.text != "pos" || expr.args.empty()) return false;
            const Expr& arg = *expr.args[0];
            if (!arg.basep) return false;
            if (arg.basep->kind != TypeDef::ENUM) return staticInteger(arg, out);
            if (!arg.declp || arg.declp->cls != NameClass::LITERAL) return false;
            const std::vector<std::string>& literals = arg.basep->literals;
            out = std::find(literals.begin(), literals.end(), arg.declp->targetp()->name)
                  - literals.begin();
            break;
        }
        case Expr::UNARY:
            if (!predefined || !staticInteger(*expr.a, a)) return false;
            if (expr.text == "abs") {
                out = std::abs(a);
            } else {
                out = expr.text == "-" ? -a : a;
            }
            break;
        case Expr::BINARY:
            if (!predefined || !staticInteger(*expr.a, a) || !staticInteger(*expr.b, b)) {
                return false;
            }
            if (expr.text == "+") {
                out = a + b;
            } else if (expr.text == "-") {
                out = a - b;
            } else if (expr.text == "*") {
                out = a * b;
            } else if (expr.text == "**") {
                out = 1;
                for (int64_t i = 0; i < b && std::abs(out) <= LIMIT; ++i) out *= a;
                return b >= 0 && b <= 64 && std::abs(out) <= LIMIT;
            } else if (!b) {
                return false;
            } else if (expr.text == "/") {
                out = a / b;
            } else if (expr.text == "rem") {
                out = a % b;
            } else if (expr.text == "mod") {
                out = (a % b + b) % b;
            } else {
                return false;
            }
            break;
        default: return false;
        }
        return std::abs(out) <= LIMIT;
    }

    //! The type of the values between the bounds that an attribute gives: of a scalar type, or
    //! the index of one dimension of an array
    const TypeDef* rangeOf(const Expr& attr, const TypeDef& type) {
        if (type.isScalar() && attr.text != "length") return &type;
        if (type.kind != TypeDef::ARRAY) {
            error(attr.flp, "'" + attr.text + " of " + typeName(&type) + ", which is no array");
            return nullptr;
        }
        int64_t dimension = 1;
        if (!attr.args.empty() && !staticInteger(*attr.args[0], dimension)) {
            // Which one it is follows from the value
            const bool same = std::all_of(type.indexes.begin(), type.indexes.end(),
                                          [&](const auto* p) { return p == type.indexes[0]; });
            return same ? type.indexes[0] : nullptr;
        }
        if (dimension < 1 || dimension > static_cast<int64_t>(type.indexes.size())) {
            error(attr.flp, typeName(&type) + " has no dimension " + std::to_string(dimension));
            return nullptr;
        }
        return type.indexes[static_cast<std::size_t>(dimension - 1)];
    }
    Options attributeOptions(Expr& expr) {
        const std::string& name = expr.text;
        static const std::set<std::string> pathNames{"instance_name", "path_name", "simple_name"};
        if (pathNames.count(name)) {
            // The prefix is any named entity, such as a design unit
            const Denoted denoted = denote(*expr.a);
            if (!denoted.decls.empty() && denoted.decls[0]->isObject()) settle(*expr.a, nullptr);
            return one(m_stringp);
        }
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
        error(expr.flp, "unknown attribute '" + name + "' (IEEE 1076-2008 16.2)");
        return Options::unknown();
    }

    Options selectedOptions(Expr& expr) {
        const Denoted denoted = denote(expr);
        if (!denoted.decls.empty()) return nameOptions(expr, denoted.decls);
        // What the prefix names is no value, so this is not a record element
        const Denoted prefix = denote(*expr.a);
        if (prefix.regionp || prefix.library) {
            error(expr.flp, "'" + expr.a->text + "' does not declare '" + expr.text
                                + "' (IEEE 1076-2008 12.3)");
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
        case Expr::STRING_LIT:
            if (expr.predefined) return one(m_stringp);
            out.any = Options::STRING;
            return out;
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
            const Denoted denoted = expr.a ? denote(*expr.a) : Denoted{};
            const DeclarationList& decls = expr.a ? denoted.decls : lookup(name);
            if (decls.empty()) {
                error(expr.flp, expr.a ? whyInvisible(selected(*expr.a)) : whyInvisible(name));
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
            const auto add = [&](const TypeDef* typep, const Declaration* const declp,
                                 const bool call, const int conversions = 0) {
                if (typep && typep->kind == TypeDef::ACCESS) typep = typep->elementp;
                if (!typep) {
                    out.any = Options::UNKNOWN;
                } else if (typep->isVector()) {
                    Option option{typep};
                    option.declp = declp;
                    option.prefixp = typep;
                    option.conversions = conversions;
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
                for (const Option& option : prefixes.list) {
                    add(option.typep, nullptr, false, option.conversions);
                }
            }
            if (out.list.empty() && out.any == Options::NONE) {
                error(expr.flp, "the prefix of a slice is not a one-dimensional array");
                return Options::unknown();
            }
            return out;
        }
        case Expr::ATTR: return attributeOptions(expr);
        case Expr::QUAL:
            if (const Declaration* const markp
                = findMark(joined(expr.prefix, expr.text), expr.flp)) {
                out = one(markp->typep);
                if (out.list.empty()) return out;
                out.list[0].role = Expr::ROLE_QUALIFIED;
                out.list[0].declp = markp;
                return out;
            }
            return one(nullptr);
        case Expr::SELECTED: return selectedOptions(expr);
        case Expr::CONVERSION: return Options::unknown();  // Made of an INDEX once it is bound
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
            expr.role = Expr::ROLE_UNKNOWN;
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
        if (wantp && chosen.typep && chosen.typep != wantp && !chosen.convertible) {
            warnConversion(expr.flp, *chosen.typep, *wantp);
        }
        expr.basep = wantp ? wantp : chosen.typep;
        expr.declp = chosen.declp;
        expr.role = chosen.role;
        if (chosen.declp && expr.kind != Expr::QUAL) {
            traceUse(expr.kind == Expr::INDEX ? expr.a->flp : expr.flp, chosen.declp,
                     expr.kind == Expr::BINARY || expr.kind == Expr::UNARY);
        }
        settleOperands(expr, chosen);
        noteRangeUse(expr);
    }

    //==================================================================
    // Where the index range of an object matters, and not only its length. It does not where the
    // code takes elements by their place: `x(i)` for an `i` in `x'range`, or `x(x'left)`.

    //! The object with the index range of an array: itself, or the one it takes that from
    const Declaration* rangedObject(const Expr& expr) const {
        if (expr.kind != Expr::NAME || !expr.declp || !expr.declp->isObject()) return nullptr;
        const Declaration* declp = expr.declp;
        while (true) {
            const auto it = m_rangeOf.find(declp);
            const Declaration* const nextp = it == m_rangeOf.end() ? declp->aliasOfp : it->second;
            if (!nextp || nextp == declp) break;
            declp = nextp;
        }
        return declp->typep && declp->typep->kind == TypeDef::ARRAY ? declp : nullptr;
    }
    static void rangeMatters(const Declaration* const declp, FileLine* const flp) {
        FileLine*& firstp = const_cast<Declaration*>(declp)->rangeUsep;
        if (!firstp || flp->operatorCompare(*firstp) < 0) firstp = flp;
    }
    //! The object whose range an expression is, or whose elements it counts. That matters unless
    //! the caller takes it as a place.
    const Declaration* takePlace(const Expr& expr) {
        const auto it = m_places.find(&expr);
        if (it == m_places.end()) return nullptr;
        const Declaration* const declp = it->second.first;
        m_places.erase(it);
        return declp;
    }
    void noteRangeUse(const Expr& expr) {
        if (expr.kind == Expr::NAME) {
            const auto it = m_placeLoops.find(expr.declp);
            if (it != m_placeLoops.end()) m_places[&expr] = {it->second, expr.flp};
            return;
        }
        if (expr.kind != Expr::ATTR && expr.kind != Expr::INDEX && expr.kind != Expr::SLICE)
            return;
        const Declaration* const declp = expr.a ? rangedObject(*expr.a) : nullptr;
        if (!declp) return;
        if (expr.kind == Expr::ATTR) {
            if (expr.text == "left" || expr.text == "right" || expr.text == "range"
                || expr.text == "reverse_range") {
                m_places[&expr] = {declp, expr.flp};
            } else if (expr.text == "high" || expr.text == "low" || expr.text == "ascending") {
                rangeMatters(declp, expr.flp);
            }
        } else if (expr.kind == Expr::SLICE || expr.args.empty()
                   || takePlace(*expr.args[0]) != declp) {
            rangeMatters(declp, expr.flp);
        }
    }

    //! Bind the actuals of a call and put them in the order of their formals. The defaults of a
    //! generic subprogram are its own, and not those of its actual, which the instance gives.
    void settleActuals(const Declaration& decl, Expr& call) {
        const Match match = matchCall(decl, call.args, call.formalNames);
        std::map<std::size_t, ExprP> actuals;
        for (std::size_t i = 0; i < call.args.size(); ++i) {
            if (isOpen(call.args[i])) continue;
            settle(*call.args[i], decl.formals[match.formals[i]].typep);
            actuals[match.formals[i]] = std::move(call.args[i]);
        }
        for (std::size_t i = 0; i < decl.formals.size() && decl.targetp()->generic; ++i) {
            const Expr* const initp = decl.formals[i].initp;
            if (initp && !actuals.count(i)) actuals[i] = cloneExpr(*initp);
        }
        call.args.clear();
        call.formalNames.clear();
        for (auto& entry : actuals) {
            call.formalPlaces.push_back(entry.first);
            call.args.push_back(std::move(entry.second));
        }
        if (actuals.empty() || actuals.rbegin()->first + 1 == actuals.size()) {
            call.formalPlaces.clear();
        }
    }
    //! The value of an actual goes to its formal, or the other way round
    void associate(const Declaration::Formal& formal, const Expr& actual) {
        const bool out = formal.mode != PortMode::INPUT;
        if (formal.objectp) {
            if (formal.mode != PortMode::OUTPUT) m_values.give(*formal.objectp, actual);
            if (out) m_values.assign(actual, *formal.objectp);
        } else if (out) {
            m_values.assignUnknown(actual);
        }
    }
    //! Write a call as one, once its operands are bound
    void finishCall(Expr& expr, const Declaration& decl) {
        rewriteCall(expr, decl);
        for (std::size_t i = 0; i < expr.args.size(); ++i) {
            associate(decl.formals[expr.formalOf(i)], *expr.args[i]);
        }
    }
    void makeCall(Expr& expr, const Declaration& decl) {
        settleActuals(decl, expr);
        finishCall(expr, decl);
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
            prefix.role = Expr::ROLE_VALUE;
            if (!chosen.declp->isObject()) makeCall(prefix, *chosen.declp);
            nameDeclared(prefix);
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

    //! Write `mark(operand)` as the conversion that it is
    static void makeConversion(Expr& expr, const Declaration& mark) {
        expr.kind = Expr::CONVERSION;
        expr.role = Expr::ROLE_CONVERSION;
        expr.declp = &mark;
        expr.basep = mark.typep;
        expr.text = expr.a->text;
        expr.spelling = expr.a->spelling;
        expr.prefix = selected(*expr.a);
        expr.prefix.pop_back();
        expr.a = std::move(expr.args[0]);
        expr.args.clear();
    }

    //! The name of an object or an enumeration literal, also if it is an expanded one. An alias of
    //! a literal is that literal. An own enumeration may have a literal `true`.
    void nameDeclared(Expr& expr) {
        if (!expr.declp) return;
        const Declaration* const targetp = expr.declp->targetp();
        if (targetp->cls == NameClass::LITERAL) {
            const std::string& name = targetp->name;
            const bool boolean = targetp->typep == m_booleanp;
            expr.declp = targetp;
            expr.text = name;
            if (name[0] == '\'') expr.charValue = name[1];
            expr.kind = name[0] == '\''  ? Expr::CHAR_LIT
                        : !boolean       ? Expr::NAME
                        : name == "true" ? Expr::TRUE_LIT
                                         : Expr::FALSE_LIT;
        } else if (expr.declp->isObject()) {
            if (expr.declp->deferredp) expr.declp = expr.declp->deferredp;
            expr.kind = Expr::NAME;
            expr.text = expr.declp->name;
        } else if (targetp->cls == NameClass::UNIT) {
            expr.kind = Expr::NAME;
            expr.text = targetp->name;
        } else {
            return;
        }
        expr.a.reset();
    }

    void settleOperands(Expr& expr, const Option& chosen) {
        switch (expr.kind) {
        case Expr::UNARY:
        case Expr::BINARY:
            settle(*expr.a, chosen.declp->formals[0].typep);
            if (expr.b) settle(*expr.b, chosen.declp->formals[1].typep);
            finishCall(expr, *chosen.declp);
            break;
        case Expr::CALL: makeCall(expr, *chosen.declp); break;
        case Expr::NAME:
        case Expr::TRUE_LIT:
        case Expr::FALSE_LIT:
            if (chosen.role == Expr::ROLE_CALL) makeCall(expr, *chosen.declp);
            nameDeclared(expr);
            break;
        case Expr::INDEX:
            if (chosen.role == Expr::ROLE_CONVERSION) {
                settle(*expr.args[0], nullptr);
                checkConversion(expr, *chosen.typep, expr.args[0]->basep);
                makeConversion(expr, *chosen.declp);
                break;
            }
            if (chosen.role == Expr::ROLE_CALL) {
                makeCall(expr, *chosen.declp);
                break;
            }
            settlePrefix(*expr.a, chosen);
            settleIndexes(*chosen.prefixp, expr.args);
            // The prefix is a call by now
            if (chosen.role == Expr::ROLE_CALL_INDEX) expr.role = Expr::ROLE_INDEX;
            if (chosen.role == Expr::ROLE_CALL_SLICE) expr.role = Expr::ROLE_SLICE;
            expr.declp = nullptr;
            break;
        case Expr::SLICE:
            settlePrefix(*expr.a, chosen);
            if (!expr.prefix.empty()) (void)findMark(expr.prefix, expr.flp);
            settle(*expr.b, chosen.prefixp->indexes[0]);
            settle(*expr.c, chosen.prefixp->indexes[0]);
            break;
        case Expr::SELECTED:
            if (chosen.role == Expr::ROLE_FIELD) settlePrefix(*expr.a, chosen);
            if (chosen.role == Expr::ROLE_CALL) makeCall(expr, *chosen.declp);
            nameDeclared(expr);
            break;
        case Expr::QUAL: settle(*expr.a, chosen.typep); break;
        case Expr::PHYS_LIT: expr.a.reset(); break;
        default: break;
        }
    }

    //! The literals of its characters have to exist, and to be visible (9.3.2)
    void checkString(const Expr& expr, const TypeDef& want) {
        const TypeDef* const elementp = want.elementp;
        const auto& literals = elementp->literals;
        for (const char c : std::set<char>{expr.spelling.begin(), expr.spelling.end()}) {
            const std::string literal = std::string{"'"} + c + "'";
            const DeclarationList& decls = lookup(literal);
            if (std::any_of(decls.begin(), decls.end(),
                            [&](const Declaration* p) { return p->typep == elementp; })) {
                continue;
            }
            const bool exists
                = std::find(literals.begin(), literals.end(), literal) != literals.end();
            error(expr.flp,
                  "the character " + literal
                      + (exists ? " is not visible as a value of " : " is not a value of ")
                      + typeName(elementp));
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
    //! Bind the elements of an aggregate, of an array from its given dimension on (9.3.3). An
    //! aggregate of a further dimension has no type of its own.
    void settleAggregate(Expr& expr, const TypeDef& type, const std::size_t dimension) {
        expr.basep = dimension ? nullptr : &type;
        if (type.kind == TypeDef::RECORD) return settleRecord(expr, type);
        const bool last = dimension + 1 == type.indexes.size();
        const auto element = [&](Expr& value, const bool range) {
            if (!last) {
                // The rest of the dimensions: another aggregate, or a string for the last one
                if (value.kind == Expr::AGG_OTHERS || value.kind == Expr::AGG_POSITIONAL
                    || value.kind == Expr::AGG_NAMED) {
                    settleAggregate(value, type, dimension + 1);
                } else if (dimension + 2 == type.indexes.size() && type.elementp
                           && type.elementp->isCharacter()
                           && (value.kind == Expr::BITS_LIT || value.kind == Expr::STRING_LIT)) {
                    checkString(value, type);
                } else {
                    error(value.flp, "a dimension of an array aggregate is not an aggregate");
                }
                return;
            }
            // Several elements at once: a part of the same type
            const bool part = dimension == 0 && range
                              && !fitsStrictly(options(value), type.elementp)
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
                    if (isRange(*choicep)) (void)takePlace(*choicep);
                }
            }
            element(*expr.args[i], range);
        }
    }
    void settleRecord(Expr& expr, const TypeDef& type) {
        std::vector<bool> given(type.fields.size());
        // One value for one element, or for several of one type (9.3.3.2)
        const auto elements = [&](Expr& value, const std::vector<std::size_t>& fields) {
            if (fields.empty()) return;
            const TypeDef* const typep = type.fields[fields[0]].second;
            for (const std::size_t field : fields) {
                if (given[field]) {
                    error(value.flp,
                          "the aggregate gives two values for '" + type.fields[field].first + "'");
                }
                given[field] = true;
                const TypeDef* const otherp = type.fields[field].second;
                if (typep && otherp && typep != otherp) {
                    error(value.flp, "one value for elements of " + typeName(typep) + " and of "
                                         + typeName(otherp));
                    return;
                }
            }
            settle(value, typep);
            for (const std::size_t field : fields) m_values.give(type, field, value);
        };
        const auto others = [&](Expr& value) {
            std::vector<std::size_t> fields;
            for (std::size_t i = 0; i < given.size(); ++i) {
                if (!given[i]) fields.push_back(i);
            }
            elements(value, fields);
            given.assign(given.size(), true);
        };
        if (expr.kind == Expr::AGG_OTHERS) return others(*expr.a);
        for (std::size_t i = 0; i < expr.args.size(); ++i) {
            const bool named = expr.kind == Expr::AGG_NAMED && !expr.choices[i].empty();
            if (!named) {
                if (i >= type.fields.size()) {
                    error(expr.args[i]->flp, typeName(&type) + " has no more elements");
                    return;
                }
                elements(*expr.args[i], {i});
                continue;
            }
            std::vector<std::size_t> fields;
            for (ExprP& choicep : expr.choices[i]) {
                if (isOthers(*choicep)) {
                    others(*expr.args[i]);
                    continue;
                }
                const std::size_t field = type.fieldIndex(choicep->text);
                if (choicep->kind != Expr::NAME) {
                    return error(choicep->flp, "a choice for " + typeName(&type)
                                                   + " is not the name of an element"
                                                     " (IEEE 1076-2008 9.3.3.2)");
                }
                if (field == type.fields.size()) {
                    return error(choicep->flp,
                                 typeName(&type) + " has no element '" + choicep->text + "'");
                }
                choicep->role = Expr::ROLE_FIELD;
                choicep->basep = type.fields[field].second;
                fields.push_back(field);
            }
            elements(*expr.args[i], fields);
        }
        for (std::size_t i = 0; i < given.size(); ++i) {
            if (given[i]) continue;
            error(expr.flp, "the aggregate gives no value for '" + type.fields[i].first + "'");
            return;
        }
    }

    //==================================================================
    // Complete expressions

    //! Bind an expression that gives no value to an object: a target, or the bound of a range. The
    //! context gives the type, or null if it gives none.
    void bindRead(const ExprP& exprp, const TypeDef* const wantp) {
        if (!exprp) return;
        VL_RESTORER_CLEAR(m_options);
        settle(*exprp, wantp);
    }
    //! The same for a type without metavalues, so that it does not matter where the value goes.
    //! See bindValue for the others.
    void bind(const ExprP& exprp, const TypeDef* const wantp) {
        UASSERT(!wantp || !Metavalues::canHold(wantp), "It is not known where this value goes");
        bindRead(exprp, wantp);
    }
    //! An expression whose type is known from the context, but which could not be found
    void bindIgnored(const ExprP& exprp) {
        if (!exprp) return;
        VL_RESTORER_CLEAR(m_options);
        (void)options(*exprp);
    }
    //! Bind the value that something of a known type gets, and which the caller has to report to
    //! m_values. Null if there is none.
    const Expr* bindValue(const ExprP& exprp,
                          const TypeDef* const wantp) VL_ATTR_WARN_UNUSED_RESULT {
        if (!wantp) bindIgnored(exprp);
        if (!wantp || !exprp) return nullptr;
        VL_RESTORER_CLEAR(m_options);
        settle(*exprp, wantp);
        return exprp.get();
    }
    //! The value of an assignment
    void bindAssigned(const ExprP& exprp, const TypeDef* const wantp, const Expr& target) {
        if (const Expr* const valuep = bindValue(exprp, wantp)) m_values.assign(target, *valuep);
    }
    //! The default of these objects
    void giveDefault(const Expr* const valuep, const DeclaredNames& names) {
        for (const DeclaredName& name : names) {
            if (valuep) m_values.give(*name.declp, *valuep);
        }
    }
    //! A condition: boolean, or another type through `??` (9.2.9)
    void bindCondition(const ExprP& exprp) {
        if (!exprp) return;
        VL_RESTORER_CLEAR(m_options);
        const Options& found = options(*exprp);
        if (found.any == Options::UNKNOWN) return;
        if (fitsStrictly(found, m_booleanp)) return settle(*exprp, m_booleanp);
        std::vector<const Declaration*> decls;
        for (const Declaration* const declp :
             exprp->implied ? predefined("??", found) : lookup("??")) {
            if (declp->formals.size() == 1 && declp->typep == m_booleanp
                && fitsStrictly(found, declp->formals[0].typep)) {
                decls.push_back(declp);
            }
        }
        if (decls.empty() && fits(found, m_booleanp) >= 0) return settle(*exprp, m_booleanp);
        if (decls.size() != 1) {
            error(exprp->flp, decls.empty()
                                  ? "the condition has " + typesOf(exprp.get()) + ", not boolean"
                                  : "ambiguous condition");
            return;
        }
        if (decls[0]->targetp()->standard) {  // The value of a logic type is the condition
            return settle(*exprp, decls[0]->formals[0].typep);
        }
        Expr operand{Expr::CALL};
        std::swap(operand, *exprp);
        exprp->flp = operand.flp;
        exprp->place = operand.place;
        exprp->args.push_back(std::make_unique<Expr>(std::move(operand)));
        exprp->basep = m_booleanp;
        makeCall(*exprp, *decls[0]);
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
                const bool unknown = denoted.decls.empty()
                                     && (expr.kind == Expr::NAME || expr.kind == Expr::SELECTED);
                error(expr.flp, unknown ? whyInvisible(selected(expr)) : "a range is needed here");
                return wantp;
            }
            nameType(expr, *denoted.decls[0]);
            typep = expr.basep;
        }
        expr.basep = typep;
        expr.role = Expr::ROLE_TYPE;
        noteRangeUse(expr);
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
        VL_RESTORER_CLEAR(m_options);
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
            if (fitsStrictly(left, m_universalIntegerp)
                && fitsStrictly(right, m_universalIntegerp)) {
                for (Expr* boundp : {leftp.get(), rightp.get()}) {
                    settle(*boundp, m_universalIntegerp);
                    boundp->basep = m_integerp;
                    while (boundp->kind == Expr::PAREN) {
                        boundp = boundp->a.get();
                        boundp->basep = m_integerp;
                    }
                }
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
            const Declaration* const markp
                = choice.prefix.empty() ? nullptr : findMark(choice.prefix, choice.flp);
            if (markp && markp->typep && typep && markp->typep != typep) {
                error(choice.flp, "a range of " + typeName(markp->typep) + " where one of "
                                      + typeName(typep) + " is needed");
                return true;
            }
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
                type.objectPrefix = std::move(namep);
            }
            VL_RESTORER_CLEAR(m_options);
            const Prefix prefix = attributePrefix(*objectp);
            typep = prefix.accessp && !type.elementMark ? prefix.accessp : prefix.typep;
            if (type.elementMark && typep) {
                if (typep->kind != TypeDef::ARRAY) {
                    error(type.flp, "'element of " + typeName(typep) + ", which is no array");
                }
                typep = typep->kind == TypeDef::ARRAY ? typep->elementp : nullptr;
            }
        } else if (!type.mark.empty()) {
            type.declp = findMark(joined(type.prefix, type.mark), type.flp);
            typep = baseOf(type.declp);
        }
        type.basep = typep;
        if (!type.resolution.empty()) checkResolution(type, resolutions, typep);
        bindConstraint(type, typep);
        return typep;
    }
    //! The resolution function of a subtype takes an array of its values, or in parentheses one
    //! of the values of its elements (4.6, 6.3)
    void checkResolution(TypeSpec& type, const DeclarationList& decls,
                         const TypeDef* const typep) {
        if (decls.empty()) return error(type.flp, whyInvisible(type.resolution));
        if (!typep) return;
        if (type.resolvesElements && typep->kind != TypeDef::ARRAY) {
            return error(type.flp, typeName(typep) + " is no array with elements to resolve");
        }
        const TypeDef* const valuep = type.resolvesElements ? typep->elementp : typep;
        const auto it = std::find_if(decls.begin(), decls.end(), [&](const auto* const declp) {
            if (declp->cls != NameClass::FUNCTION || declp->formals.size() != 1) return false;
            const TypeDef* const formalp = declp->formals[0].typep;
            return !valuep || !formalp
                   || (declp->typep == valuep && formalp->isVector()
                       && formalp->elementp == valuep);
        });
        if (it != decls.end()) {
            type.resolutionDeclp = (*it)->targetp();
        } else {
            error(type.flp,
                  "'" + type.resolution + "' is no resolution function for " + typeName(valuep));
        }
    }
    //! The indexes of an array type and of its elements, which constraints name one after the
    //! other: `t(r1, r2)` and `t(r1)(r2)` both go on with the next one
    class IndexLevels final {
        const TypeDef* m_typep;  // Array that has the next index, or what is not an array
        std::size_t m_index = 0;  // The next one of that

    public:
        explicit IndexLevels(const TypeDef* typep)
            : m_typep{typep} {}
        const TypeDef* typep() const { return m_typep; }
        //! The type of the next index, or null if there is none
        const TypeDef* next() {
            if (!m_typep) return nullptr;
            if (m_typep->kind == TypeDef::ACCESS) m_typep = m_typep->elementp;
            if (m_typep && m_typep->kind == TypeDef::ARRAY && m_index == m_typep->indexes.size()) {
                enterElement();
            }
            if (!m_typep || m_typep->kind != TypeDef::ARRAY) return nullptr;
            return m_typep->indexes[m_index++];
        }
        //! `(open)` leaves all index ranges of an array type to the use of the type
        void skipArray() {
            (void)next();
            if (m_typep && m_typep->kind == TypeDef::ARRAY) m_index = m_typep->indexes.size();
        }
        void enterElement() {
            if (m_typep && m_typep->kind == TypeDef::ARRAY) m_typep = m_typep->elementp;
            m_index = 0;
        }
    };
    void bindConstraint(TypeSpec& type, const TypeDef* const typep) {
        IndexLevels levels{typep};
        bindOneConstraint(type, levels, true);
        // A mark alone constrains nothing, unlike the `(open)` before other constraints
        if (isOpen(type) && !type.indexConstraints.empty()) levels.skipArray();
        bindConstraints(type.indexConstraints, levels);
    }
    static bool isOpen(const TypeSpec& part) {
        return !part.hasRange && part.memberConstraints.empty();
    }
    void bindConstraints(std::vector<TypeSpec>& parts, IndexLevels& levels) {
        for (TypeSpec& part : parts) {
            if (isOpen(part)) {
                levels.skipArray();
            } else {
                bindOneConstraint(part, levels, false);
            }
        }
    }
    void bindOneConstraint(TypeSpec& part, IndexLevels& levels, const bool outer) {
        for (TypeSpec::MemberConstraint& member : part.memberConstraints) {
            levels.enterElement();
            bindMember(member, levels.typep());
        }
        if (!part.hasRange || !part.left) return;
        if (!part.rangeMark.empty()) (void)findMark(part.rangeMark, part.flp);
        const TypeDef* const typep = levels.typep();
        const TypeDef* const wantp = outer && typep && typep->isScalar() ? typep : levels.next();
        if (wantp && !wantp->isDiscrete() && part.right) {  // Of a real or physical type
            bindRead(part.left, wantp);
            bindRead(part.right, wantp);
        } else if (wantp || !typep) {
            (void)bindRange(part.left, part.right, wantp);
        } else {
            error(part.flp, typeName(levels.typep() ? levels.typep() : typep)
                                + " cannot be constrained like this");
        }
    }
    void bindMember(TypeSpec::MemberConstraint& member, const TypeDef* const recordp) {
        const TypeDef* typep = nullptr;
        if (recordp) {
            const std::size_t field = recordp->fieldIndex(member.name);
            if (field < recordp->fields.size()) {
                typep = recordp->fields[field].second;
            } else if (recordp->kind == TypeDef::RECORD) {
                error(member.flp, typeName(recordp) + " has no element '" + member.name + "'");
                return;
            }
        }
        if (typep && typep->kind != (member.nested.empty() ? TypeDef::ARRAY : TypeDef::RECORD)) {
            error(member.flp, typeName(typep) + " cannot be constrained like this");
            return;
        }
        for (TypeSpec::MemberConstraint& nested : member.nested) bindMember(nested, typep);
        if (!member.nested.empty()) return;
        IndexLevels levels{typep};
        if (member.open) {
            levels.skipArray();
        } else {
            const TypeDef* const indexp = levels.next();
            if (!member.rangeMark.empty()) (void)findMark(member.rangeMark, member.flp);
            if (member.range) {
                VL_RESTORER_CLEAR(m_options);
                (void)bindRangeName(*member.range, indexp);
            }
            if (member.lo) (void)bindRange(member.lo, member.hi, indexp);
        }
        bindConstraints(member.elementConstraints, levels);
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
    void add(Declaration* const declp) {
        declp->inp = m_regionp;
        for (Region* scopep = m_regionp; scopep; scopep = scopep->extendsp) {
            for (const Declaration* const otherp : scopep->declared(declp->name)) {
                if (otherp->implicit || scopep->isBorrowed(otherp)
                    || !otherp->isHomograph(*declp)) {
                    continue;
                }
                if (otherp->deferred && scopep != m_regionp && declp->cls == NameClass::CONSTANT) {
                    continue;
                }
                if (declp->isOverloadable() && otherp->targetp() == declp->targetp()) return;
                error(declp->flp,
                      declp->describe()
                          + " is already declared in this region (IEEE 1076-2008 12.3)");
                return;
            }
        }
        m_regionp->declare(declp);
    }

    //! The constants `x'attribute` that an attribute specification declares (7.2). A port or a
    //! generic belongs to the entity, but is accepted in the architecture.
    void nameAttributes(Decl& decl) {
        static const std::map<std::string, NameClass> classes
            = {{"component", NameClass::COMPONENT}, {"constant", NameClass::CONSTANT},
               {"file", NameClass::FILE},           {"function", NameClass::FUNCTION},
               {"label", NameClass::LABEL},         {"literal", NameClass::LITERAL},
               {"procedure", NameClass::PROCEDURE}, {"signal", NameClass::SIGNAL},
               {"subtype", NameClass::TYPE},        {"type", NameClass::TYPE},
               {"units", NameClass::UNIT},          {"variable", NameClass::VARIABLE}};
        const AttributeSpec& spec = *decl.attributep;
        // Otherwise a design unit, or a class that is not modelled
        const auto classIt = classes.find(spec.entityClass);
        const auto add = [&](const std::string& name) {
            decl.names.emplace_back(name + decl.type.mark, name + decl.type.mark);
        };
        for (const AttributeSpec::Name& entity : spec.names) {
            const DeclarationList& decls = lookup(entity.name);
            if (classIt != classes.end() && decls.empty()) {
                error(entity.flp, whyInvisible(entity.name));
            } else if (classIt != classes.end()
                       && std::none_of(decls.begin(), decls.end(), [&](const auto* const declp) {
                              return declp->cls == classIt->second;
                          })) {
                error(entity.flp, "'" + entity.spelling + "' is not of the class '"
                                      + spec.entityClass + "' (IEEE 1076-2008 7.2)");
            }
            if (!entity.hasSignature) add(entity.name);
        }
        if ((!spec.all && !spec.others) || classIt == classes.end()) return;
        std::set<std::string> names;
        for (const auto& entry : m_regionp->all()) {
            const bool found = std::any_of(
                entry.second.begin(), entry.second.end(), [&](const Declaration* const declp) {
                    return declp->cls == classIt->second && !declp->implicit;
                });
            // The constants of other attributes have a name with a tick
            if (!found || !std::isalpha(static_cast<unsigned char>(entry.first[0]))
                || entry.first.find('\'') != std::string::npos) {
                continue;
            }
            const std::string attribute = entry.first + decl.type.mark;
            if (spec.others && !m_regionp->declared(attribute).empty()) continue;
            names.insert(entry.first);
        }
        for (const std::string& name : names) add(name);
    }
    void declareObjects(Decl& decl) {
        if (decl.attributep) nameAttributes(decl);
        const NameClass cls = decl.kind == Decl::SIGNAL     ? NameClass::SIGNAL
                              : decl.kind == Decl::CONSTANT ? NameClass::CONSTANT
                              : decl.kind == Decl::VARIABLE ? NameClass::VARIABLE
                                                            : NameClass::FILE;
        const TypeDef* typep = nullptr;
        const Declaration* rangeOfp = nullptr;
        const Expr* valuep = nullptr;
        {
            Pending pending{m_regionp};
            for (const auto& name : decl.names) pending.add(name.first);
            typep = bindType(decl.type);
            // An object with `x'range` or `x'subtype`
            if (decl.type.hasRange && !decl.type.right && decl.type.left->text == "range") {
                rangeOfp = takePlace(*decl.type.left);
            } else if (!decl.type.elementMark && decl.type.objectPrefix) {
                rangeOfp = rangedObject(*decl.type.objectPrefix);
            }
            valuep = bindValue(decl.init, decl.kind == Decl::FILE ? m_stringp : typep);
            bind(decl.fileMode, m_fileModep);
        }
        for (DeclaredName& name : decl.names) {
            Declaration* const declp = m_all.newDecl(cls, name.first);
            name.declp = declp;
            declp->flp = decl.flp;
            declp->typep = typep;
            if (rangeOfp) m_rangeOf[declp] = rangeOfp;
            if (cls == NameClass::CONSTANT) {
                declp->initp = decl.init.get();
                declp->deferred = !decl.init;
                // The full declaration of a deferred constant is the same constant (6.4.2.2)
                for (const Region* p = m_regionp->extendsp; p; p = p->extendsp) {
                    for (const Declaration* const earlierp :
                         const_cast<Region*>(p)->declared(name.first)) {
                        if (!earlierp->deferred) continue;
                        declp->aliasOfp = declp->deferredp = earlierp;
                        name.declp = earlierp;
                    }
                }
            }
            add(declp);
        }
        giveDefault(valuep, decl.names);
    }

    const TypeDef* declareType(TypeDecl& decl, const Declaration& self) {
        Pending pending{m_regionp};
        if (decl.kind != TypeDecl::PHYSICAL) pending.add(decl.name);
        TypeDef* defp = nullptr;
        const auto define = [&](const TypeDef::Kind kind) {
            defp = m_all.newType(kind);
            defp->name = decl.name;
            defp->scope = m_regionp->name;
            defp->declp = &self;
            defp->regionp = m_regionp;
            defp->flp = decl.flp;
        };
        switch (decl.kind) {
        case TypeDecl::ENUM:
            define(TypeDef::ENUM);
            for (DeclaredName& literal : decl.literals) {
                defp->literals.push_back(literal.first);
                literal.declp = declare(NameClass::LITERAL, literal.first, decl.flp, defp);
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
                Declaration* const declp = declare(NameClass::UNIT, unit.name, unit.flp, defp);
                if (unit.value) (void)physicalValue(*unit.value, declp->factor);
            }
            break;
        case TypeDecl::SUBTYPE: {
            if (!decl.isNumeric) return bindType(decl.base);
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
        if (!index.isGiven()) return bindRange(index.left, index.right, nullptr);
        index.declp = findMark(joined(index.prefix, index.mark), index.flp);
        const TypeDef* const typep = baseOf(index.declp);
        index.basep = typep;
        if (index.left) (void)bindRange(index.left, index.right, typep);
        return typep;
    }
    const Declaration* viewDeclp(TypeSpec& mark) {
        const Denoted denoted = denote(joined(mark.prefix, mark.mark));
        if (denoted.decls.size() == 1 && denoted.decls[0]->cls == NameClass::VIEW) {
            return mark.declp = denoted.decls[0];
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
            const TypeDef* typep = alias.mark.isGiven() ? bindType(alias.mark) : nullptr;
            const bool converse = designator.kind == Expr::ATTR && designator.text == "converse";
            const Denoted denoted = denote(converse ? *designator.a : designator);
            VL_RESTORER_CLEAR(m_options);
            if (alias.hasSignature) {
                std::vector<const TypeDef*> formals;
                for (TypeSpec& type : alias.signature) formals.push_back(bindType(type));
                const TypeDef* const resultp
                    = alias.signatureReturn.isGiven() ? bindType(alias.signatureReturn) : nullptr;
                const Declaration* const targetp
                    = findProfile(denoted.decls, formals, resultp,
                                  resultp ? NameClass::FUNCTION : NameClass::PROCEDURE);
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
            } else if (!denoted.decls.empty() && denoted.decls[0]->isOverloadable()) {
                error(alias.flp, "an alias of " + denoted.decls[0]->describe()
                                     + " needs a signature (IEEE 1076-2008 6.6.3)");
                return;
            } else if (denoted.decls.empty() || denoted.decls[0]->isObject()) {
                if (typep) {
                    settle(designator, typep);
                } else {
                    settle(designator, nullptr);
                    typep = designator.basep;
                }
                // The class of the object that the name starts with
                const Expr* rootp = &designator;
                while (rootp->kind != Expr::EXTERNAL && rootp->a && !rootp->declp) {
                    rootp = rootp->a.get();
                }
                const Declaration* const objectp = rootp->declp;
                const bool external = rootp->kind == Expr::EXTERNAL;
                const NameClass cls = objectp && objectp->isObject()        ? objectp->cls
                                      : external && rootp->text == "signal" ? NameClass::SIGNAL
                                      : external && rootp->text == "variable"
                                          ? NameClass::VARIABLE
                                          : NameClass::CONSTANT;
                declp = m_all.newDecl(cls, name);
                if (rootp == &designator) declp->aliasOfp = objectp;
                if (objectp && objectp->isObject()) declp->partOfp = objectp;
                if (alias.mark.hasRange) m_rangeOf[declp] = nullptr;
                declp->typep = typep;
                m_values.rename(*declp, designator);
            } else {
                const Declaration* const targetp = denoted.decls[0];
                designator.declp = targetp;
                declp = m_all.newDecl(targetp->cls, name);
                declp->typep = targetp->typep;
                declp->formals = targetp->formals;
                declp->generics = targetp->generics;
                declp->regionp = targetp->regionp;
                declp->componentp = targetp->componentp;
                declp->converse = converse;
                declp->aliasOfp = targetp;
            }
            declp->flp = alias.flp;
            alias.declp = declp;
        }
        add(declp);
        if (declp->cls == NameClass::TYPE && declp->typep) m_regionp->addAliased(declp->typep);
    }
    //! The subprogram with these parameter types and this result. A function without parameters
    //! can also be an enumeration literal.
    static const Declaration* findProfile(const DeclarationList& decls,
                                          const std::vector<const TypeDef*>& formals,
                                          const TypeDef* const resultp, const NameClass cls) {
        for (const Declaration* const declp : decls) {
            const bool literal = declp->cls == NameClass::LITERAL && cls == NameClass::FUNCTION;
            if ((declp->cls != cls && !literal) || declp->typep != resultp) continue;
            const bool same = std::equal(
                formals.begin(), formals.end(), declp->formals.begin(), declp->formals.end(),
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
                const Expr* const valuep = bindValue(formal.init, typep);
                for (DeclaredName& name : formal.names) {
                    Declaration::Formal out;
                    out.name = name.first;
                    out.typep = typep;
                    out.flp = formal.flp;
                    out.cls = formal.cls;
                    if (out.cls == FormalDecl::CONSTANT && formal.mode != PortMode::INPUT) {
                        out.cls = FormalDecl::VARIABLE;
                    }
                    out.mode = formal.mode;
                    out.isFile = formal.isFile;
                    out.hasDefault = formal.init != nullptr;
                    out.initp = formal.init.get();
                    const NameClass cls = formal.isFile                     ? NameClass::FILE
                                          : out.cls == FormalDecl::SIGNAL   ? NameClass::SIGNAL
                                          : out.cls == FormalDecl::VARIABLE ? NameClass::VARIABLE
                                                                            : NameClass::CONSTANT;
                    Declaration* const objectp = m_all.newDecl(cls, name.first);
                    objectp->flp = formal.flp;
                    objectp->typep = typep;
                    name.declp = objectp;
                    formals.push_back(objectp);
                    out.objectp = objectp;
                    decl.formals.push_back(out);
                }
                giveDefault(valuep, formal.names);
            }
            if (spec.kind == SubprogramDecl::FUNCTION) {
                decl.typep = bindType(const_cast<TypeSpec&>(spec.returnType));
            }
        }
        for (Declaration* const formalp : formals) add(formalp);
    }

    void declareSubprogram(SubprogramDecl& subp) {
        const std::string name = foldedName(subp.name);
        Region* const regionp = m_all.newRegion(name, m_regionp);
        m_subprograms.push_back({subp, regionp, true});
        declareSubprogram(subp, name, regionp);
        m_subprograms.pop_back();
    }
    void declareSubprogram(SubprogramDecl& subp, const std::string& name, Region* const regionp) {
        const NameClass cls
            = subp.kind == SubprogramDecl::FUNCTION ? NameClass::FUNCTION : NameClass::PROCEDURE;
        Declaration* declp = m_all.newDecl(cls, name);
        declp->flp = subp.flp;
        declareSpecification(subp, *declp, regionp);
        m_subprograms.back().inDefault = false;
        // A body completes its declaration, which may be in the package declaration
        Declaration* earlierp = nullptr;
        for (Region* scopep = m_regionp; scopep && !earlierp; scopep = scopep->extendsp) {
            for (const Declaration* const p : scopep->declared(name)) {
                if (p->cls == cls && !p->implicit && !p->aliasOfp && p->sameProfile(*declp)) {
                    earlierp = const_cast<Declaration*>(p);
                }
            }
        }
        if (earlierp) {
            if (!subp.hasBody || !earlierp->subprogramp || earlierp->subprogramp->hasBody) {
                const std::string what = earlierp->describe();
                error(subp.flp,
                      what + " is already declared in this region (IEEE 1076-2008 12.3)"
                          + (what.find("std_ulogic_vector") == std::string::npos
                                 ? ""
                                 : "; std_logic_vector is a subtype of std_ulogic_vector since "
                                   "VHDL-2008, and no other type"));
            }
        } else {
            add(declp);
            earlierp = declp;
        }
        for (std::size_t i = 0; i < declp->formals.size() && earlierp != declp; ++i) {
            // The formals of the body are those of the declaration
            m_values.pass(*earlierp->formals[i].objectp, *declp->formals[i].objectp);
            m_values.pass(*declp->formals[i].objectp, *earlierp->formals[i].objectp);
        }
        earlierp->subprogramp = &subp;
        subp.declp = earlierp;
        if (!subp.hasBody) return;
        regionp->visible.clear();  // The body sees the subprogram itself
        RegionScope scope{*this, regionp};
        VL_RESTORER(m_functionp);
        m_functionp = earlierp;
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
        for (const Decl& decl : part.decls) {
            for (const DeclaredName& name : decl.names) m_regionp->later.insert(name.first);
        }
        for (const TypeDecl& decl : part.types) m_regionp->later.insert(decl.name);
        for (const AliasDecl& decl : part.aliases) m_regionp->later.insert(decl.name);
        for (const SubprogramDecl& decl : part.subprograms) m_regionp->later.insert(decl.name);
        addItems(items, part.decls, [this](Decl& decl) { declareObjects(decl); });
        addItems(items, part.types, [this](TypeDecl& decl) {
            Declaration* const declp = m_all.newDecl(
                decl.kind == TypeDecl::VIEW ? NameClass::VIEW : NameClass::TYPE, decl.name);
            declp->flp = decl.flp;
            declp->typep = declareType(decl, *declp);
            add(declp);
            decl.declp = declp;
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
        const std::string& root = use.lib.empty() ? use.pkg : use.lib;
        Denoted prefix = denoteRoot(root);
        if (prefix.decls.empty()) return error(use.flp, whyInvisible(root));
        if (!use.lib.empty()) prefix = select(prefix, use.pkg, use.lib);
        if (prefix.library) {
            if (use.decl.empty()) return m_regionp->use({nullptr, "", nullptr, nullptr, root});
            const Declaration* const unitp = unitDeclp(root, use.decl);
            if (!unitp) {
                return error(use.flp, "design unit '" + use.decl
                                          + "' was not analyzed (IEEE 1076-2008 13.5)");
            }
            return m_regionp->use({nullptr, use.decl, unitp, nullptr, ""});
        }
        if (prefix.decls.empty() || prefix.decls[0]->cls != NameClass::PACKAGE) {
            return error(use.flp,
                         "design unit '" + use.pkg + "' was not analyzed (IEEE 1076-2008 13.5)");
        }
        if (!prefix.decls[0]->generics.empty() && !isAround(prefix.regionp)) {
            return error(use.flp, "'" + use.pkg + "' is a generic package, not an instance");
        }
        if (!prefix.regionp) return;  // A circle of packages, or reported already
        Region::Use out{prefix.regionp, use.decl, nullptr, nullptr, ""};
        if (!use.decl.empty()) {
            const DeclarationList& decls = out.regionp->declared(use.decl);
            if (decls.empty()) {
                return error(use.flp, "package '" + use.pkg + "' does not declare '" + use.decl
                                          + "' (IEEE 1076-2008 12.3)");
            }
            if (decls[0]->cls == NameClass::TYPE) out.typep = decls[0]->typep;
        }
        m_regionp->use(out);
    }
    //! `context lib.name;` stands for the clauses of that context, which are bound in a region of
    //! their own (13.3)
    void bindContext(const ContextReference& reference) {
        const std::string& library = reference.names.front();
        const std::string& name = reference.names.back();
        if (lookup(library).empty()) return error(reference.flp, whyInvisible(library));
        if (library == "ieee" && (name == "ieee_std_context" || name == "ieee_bit_context")) {
            m_regionp->addLibrary("ieee");
            // The IEEE library has two (16.8)
            const auto use = [&](const char* const packagep) {
                m_regionp->use({m_all.standardp(packagep), "", nullptr, nullptr, ""});
            };
            if (name == "ieee_bit_context") return use("numeric_bit");
            use("std_logic_1164");
            return use("numeric_std");
        }
        const auto it = m_contexts.find(name);
        if (it == m_contexts.end())
            return error(reference.flp,
                         "design unit '" + name + "' was not analyzed (IEEE 1076-2008 13.5)");
        const Region* const regionp = regionOf(*it->second);
        const std::set<std::string>& needed = it->second->neededPackages;
        m_unitp->neededPackages.insert(needed.begin(), needed.end());
        if (!regionp) return error(reference.flp, "context '" + name + "' refers to itself");
        for (const std::string& libraryName : regionp->libraries) {
            m_regionp->addLibrary(libraryName);
        }
        for (const Region::Use& use : regionp->uses) m_regionp->use(use);
    }
    //! The clauses of a context declaration, or null within itself
    const Region* regionOf(ContextUnit& unit) {
        const auto pair = m_contextRegions.emplace(&unit, nullptr);
        if (!pair.second) return pair.first->second;
        Region* const regionp = m_all.newRegion("", nullptr);
        const UnitScope scope{*this, regionp, unit};
        bindClause(unit, nullptr);
        return pair.first->second = regionp;
    }
    //! What the context clause of a unit makes visible in the innermost region
    void bindClause(const ContextClause& clause, const std::function<bool(SourcePlace)>& within) {
        std::vector<Item> items;
        const auto add = [&](const auto& nodes, const auto& func) {
            for (const auto& node : nodes) {
                if (within && within(node.place)) continue;
                items.push_back({node.place, [&node, func]() { func(node); }});
            }
        };
        add(clause.libraries, [this](const LibraryName& p) { m_regionp->addLibrary(p.name); });
        add(clause.uses, [this](const UseClause& use) { bindUse(use); });
        add(clause.contexts, [this](const ContextReference& p) { bindContext(p); });
        inOrder(items);
    }
    template <typename T_Unit>
    void bindContextOf(const T_Unit& unit) {
        bindClause(unit, [&unit](const SourcePlace& place) { return isWithin(unit, place); });
    }
    //! The region of a primary unit around its own, with what its context clause makes visible
    template <typename T_Unit>
    Region* contextRegionp(T_Unit& unit) {
        Region* const regionp = m_all.newRegion("", nullptr);
        const UnitScope scope{*this, regionp, unit};
        bindContextOf(unit);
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
            unit.packages.push_back(&inst);
            items.push_back({inst.place.begin, [this, &inst]() {
                                 Declaration* const declp
                                     = m_all.newDecl(NameClass::PACKAGE, inst.name);
                                 declp->flp = inst.flp;
                                 declp->regionp = instantiate(inst);
                                 add(declp);
                             }});
        }
    }

    //==================================================================
    // Interfaces and design units

    //! Make the text that -G gives a generic its default. A shell takes quotes away, so a string
    //! and a character may come without them.
    void takeGiven(GenericDecl& generic, const TypeDef& type) {
        std::string text = generic.given;
        if (type.isVector() && type.elementp && type.elementp->isCharacter()
            && text.find('"') == std::string::npos) {
            text = '"' + text + '"';
        } else if (type.isCharacter() && text.size() == 1) {
            const std::string literal = "'" + text + "'";
            const std::vector<std::string>& all = type.literals;
            if (std::find(all.begin(), all.end(), literal) != all.end()) text = literal;
        }
        ExprP valuep = parseLiteral(text, generic.givenFlp);
        if (!valuep) {
            error(generic.givenFlp, "generic '" + generic.names[0].second + "' cannot be '"
                                        + generic.given + "': expected a literal of type "
                                        + type.name);
            return;
        }
        if (type.isReal()) {  // An integer is one too
            Expr& literal = valuep->a ? *valuep->a : *valuep;
            if (literal.kind == Expr::INT_LIT) {
                literal.kind = Expr::REAL_LIT;
                literal.realValue = static_cast<double>(literal.intValue);
            }
        }
        generic.init = std::move(valuep);
    }
    void declareGenerics(std::vector<GenericDecl>& generics, Declaration& decl) {
        for (auto it = generics.begin(); it != generics.end();) {
            const auto endIt
                = std::find_if(it + 1, generics.end(),
                               [](const GenericDecl& generic) { return !generic.sameAsLast; });
            if (it->isType || it->isSubprogram) {
                declareGeneric(*it, decl);
            } else {
                declareConstants(it, endIt, decl);
            }
            it = endIt;
        }
    }
    //! Declare the generics of one declaration, which may not name each other
    void declareConstants(std::vector<GenericDecl>::iterator begin,
                          std::vector<GenericDecl>::iterator end, Declaration& decl) {
        std::vector<std::pair<const TypeDef*, const Expr*>> bound;  // Type and default of each
        {
            Pending pending{m_regionp};
            for (auto it = begin; it != end; ++it) pending.add(it->names[0].first);
            for (auto it = begin; it != end; ++it) {
                const TypeDef* const typep = bindType(it->type);
                if (it->givenFlp && typep) takeGiven(*it, *typep);
                bound.emplace_back(typep, bindValue(it->init, typep));
            }
        }
        for (auto it = begin; it != end; ++it) {
            const auto& typeAndValue = bound[it - begin];
            DeclaredName& name = it->names[0];
            Declaration::Formal out;
            out.typep = typeAndValue.first;
            out.hasDefault = it->init != nullptr;
            out.name = name.first;
            out.flp = it->flp;
            name.declp = declare(NameClass::CONSTANT, name.first, it->flp, out.typep);
            out.objectp = name.declp;
            decl.generics.push_back(out);
            giveDefault(typeAndValue.second, it->names);
        }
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
            generic.names[0].declp = defp->declp
                = declare(NameClass::TYPE, defp->name, generic.flp, defp);
            out.kind = Declaration::Formal::TYPE;
            out.name = defp->name;
            out.typep = defp;
            decl.generics.push_back(out);
            for (const char* const op : {"=", "/="}) {
                for (const Declaration* const declp : m_regionp->operationsOf(defp, op)) {
                    if (declp->generic) generic.subprogramps.push_back(declp);
                }
            }
            return;
        }
        const std::string name = foldedName(generic.names[0].first);
        Declaration* const declp
            = m_all.newDecl(generic.spec->kind == SubprogramDecl::FUNCTION ? NameClass::FUNCTION
                                                                           : NameClass::PROCEDURE,
                            name);
        declp->flp = generic.flp;
        declareSpecification(*generic.spec, *declp, m_all.newRegion(name, m_regionp));
        TypeMap types;
        declp->generic = true;
        if (generic.defaultName.size() == 1 && generic.defaultName[0] != "<>") {
            const std::vector<std::string> names{foldedName(generic.defaultName[0])};
            out.defaultp = conforming(denote(names).decls, *declp, types);
            if (!out.defaultp) errorNoActual(generic.flp, *declp, names, types);
        }
        add(declp);
        out.kind = Declaration::Formal::SUBPROGRAM;
        out.name = name;
        out.declp = declp;
        out.hasDefault = !generic.defaultName.empty();
        decl.generics.push_back(out);
        generic.subprogramps.push_back(declp);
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
                    out.typep = port.type.isGiven() ? bindType(port.type)
                                : viewp             ? viewp->typep
                                                    : nullptr;
                } else {
                    out.typep = bindType(port.type);
                }
                const Expr* const valuep = bindValue(port.init, out.typep);
                out.cls = FormalDecl::SIGNAL;
                out.mode = port.isView ? PortMode::INOUT : port.dir;
                out.hasDefault = port.init != nullptr;
                for (DeclaredName& name : port.names) {
                    out.name = name.first;
                    out.flp = port.flp;
                    Declaration* const signalp = m_all.newDecl(NameClass::SIGNAL, name.first);
                    signalp->flp = port.flp;
                    signalp->typep = out.typep;
                    name.declp = signalp;
                    signals.push_back(signalp);
                    out.objectp = signalp;
                    decl.formals.push_back(out);
                }
                giveDefault(valuep, port.names);
            }
        }
        for (Declaration* const signalp : signals) add(signalp);
    }
    void declareComponent(ComponentDecl& component) {
        Declaration* const declp = m_all.newDecl(NameClass::COMPONENT, component.name);
        declp->flp = component.flp;
        declp->componentp = &component;
        {
            RegionScope scope{*this, component.name};
            declareGenerics(component.generics, *declp);
            declarePorts(component.ports, *declp);
            m_componentRegionps[declp] = m_regionp;
        }
        add(declp);
    }

    Region* declarePackage(PackageInfo& info) {
        if (info.started) return info.declp->regionp;  // Null within a circle of packages
        info.started = true;
        if (info.instancep) {
            const UnitScope scope{*this, contextRegionp(*info.instancep), *info.instancep};
            info.declp->regionp = instantiate(*info.instancep);
            if (info.declp->regionp) info.declp->regionp->packagep = info.declp;
            return info.declp->regionp;
        }
        PackageUnit& unit = *info.unitp;
        const UnitScope around{*this, contextRegionp(unit), unit};
        m_regionp->declare(info.declp);
        info.declp->regionp = m_all.newRegion(unit.name, m_regionp);
        info.declp->regionp->packagep = info.declp;
        unit.regionp = info.declp->regionp;
        const RegionScope scope{*this, info.declp->regionp};
        declareGenerics(unit.generics, *info.declp);
        bindPackagePart(unit);
        return info.declp->regionp;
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
        if (!specp)
            return error(unit.flp,
                         "package body '" + unit.name + "' has no package specification");
        Region* const regionp = m_all.newRegion(unit.name, specp);
        regionp->extendsp = specp;
        unit.regionp = specp;
        const UnitScope scope{*this, regionp, unit};
        bindContextOf(unit);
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
        const auto declIt = map.decls.find(typep->declp);
        if (declIt != map.decls.end()) copyp->declp = declIt->second;
        copyp->elementp = substitute(typep->elementp, map);
        for (const TypeDef*& indexp : copyp->indexes) indexp = substitute(indexp, map);
        for (auto& field : copyp->fields) field.second = substitute(field.second, map);
        return copyp;
    }
    void substitute(std::vector<Declaration::Formal>& formals, TypeMap& map) {
        for (Declaration::Formal& formal : formals) formal.typep = substitute(formal.typep, map);
    }
    //! What a declaration of the generic unit is in the instance
    const Declaration* substitute(const Declaration* const declp, TypeMap& map) {
        const auto it = map.decls.find(declp);
        if (it != map.decls.end()) return it->second;
        const auto typeIt = map.types.find(declp->ofTypep);
        if (!declp->ofTypep || typeIt == map.types.end()) return declp;
        // An implicit operation of a type that the unit declares
        const TypeDef* const typep = substitute(declp->ofTypep, map);
        if (!typep || !typep->regionp) return declp;
        const Declaration* const copyp
            = conforming(typep->regionp->declared(declp->name), *declp, map);
        return copyp ? copyp : declp;
    }
    //! The subprogram with the profile of a generic one after its types got their actuals
    const Declaration* conforming(const DeclarationList& decls, const Declaration& formal,
                                  TypeMap& types) {
        std::vector<const TypeDef*> formals;
        for (const Declaration::Formal& p : formal.formals) {
            formals.push_back(substitute(p.typep, types));
        }
        return findProfile(decls, formals, substitute(formal.typep, types), formal.cls);
    }
    void errorNoActual(FileLine* const flp, const Declaration& formal,
                       const std::vector<std::string>& names, TypeMap& types) {
        Declaration wanted = formal;
        wanted.name = names.back();
        wanted.typep = substitute(formal.typep, types);
        substitute(wanted.formals, types);
        error(flp, "no " + wanted.describe() + " is visible here, for the generic '" + formal.name
                       + "'");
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
                (void)bindChoice(*actual.args[i], indexes[i]);
            }
        } else {
            error(actual.flp, typeName(prefix.typep) + " cannot be constrained like this");
        }
        return prefix.typep;
    }
    //! Give each association of a map the name of its formal, so that nothing after this counts
    //! positions, and find the formals (6.5.7.1). Null after a message.
    std::vector<const Declaration::Formal*>
    formalsOf(std::vector<PortAssoc>& map, const std::vector<Declaration::Formal>& formals,
              const std::string& what, FileLine* const flp) {
        std::vector<const Declaration::Formal*> out;
        std::map<const Declaration::Formal*, bool> given;  // Whether as a whole
        const auto find = [&](const std::string& name) {
            const auto it = std::find_if(
                formals.begin(), formals.end(),
                [&](const Declaration::Formal& formal) { return formal.name == name; });
            return it == formals.end() ? nullptr : &*it;
        };
        for (PortAssoc& assoc : map) {
            // Those without a name come first
            const bool positional = assoc.formal.empty();
            const Declaration::Formal* formalp = nullptr;
            bool conversion = false;
            if (!positional) {
                assoc.formal = foldedName(assoc.formal);
                formalp = find(assoc.formal);
                // Only the formal of a port can have a conversion
                conversion = !formalp && what == "port" && isConversionForm(assoc);
                if (conversion) formalp = find(takeOperandName(assoc));
            } else if (out.size() < formals.size()) {
                formalp = &formals[out.size()];
                assoc.formal = formalp->name;
                assoc.formalSpelling = formalp->name;
            }
            out.push_back(formalp);
            if (!formalp) {
                error(assoc.flp ? assoc.flp : flp, positional
                                                       ? "more actuals than " + what + "s"
                                                       : "no " + what + " '" + assoc.formal + "'");
                continue;
            }
            const bool whole = !assoc.formalPart
                               || (conversion && assoc.formalPart->args[0]->kind == Expr::NAME);
            const auto it = given.emplace(formalp, whole);
            if (!it.second && (whole || it.first->second)) {
                error(assoc.flp ? assoc.flp : flp,
                      what + " '" + assoc.formalSpelling
                          + "' is associated more than once (IEEE 1076-2008 6.5.7.1)");
            }
        }
        return out;
    }
    //! Bind an actual, in a map, of a formal or a part of it
    void bindActual(PortAssoc& assoc, const Declaration::Formal& formal,
                    const TypeDef* const typep) {
        const Expr* const valuep = bindValue(assoc.actual, typep);
        if (!valuep) return;
        if (!assoc.formalPart && !assoc.conversion) return associate(formal, *valuep);
        const Expr& formalName = assoc.conversion ? *assoc.conversion : *assoc.formalPart;
        if (formal.mode != PortMode::OUTPUT) m_values.assign(formalName, *valuep);
        if (formal.mode != PortMode::INPUT) m_values.assign(*valuep, formalName);
    }
    //! Bind the actuals of the generics of a unit, and take the types and subprograms among them
    void bindGenericMap(std::vector<PortAssoc>& map,
                        const std::vector<Declaration::Formal>& generics, TypeMap& types,
                        FileLine* const flp, std::vector<SubprogramActual>& subprograms) {
        using Formal = Declaration::Formal;
        std::map<const Formal*, PortAssoc*> given;
        const std::vector<const Formal*> formalps = formalsOf(map, generics, "generic", flp);
        for (std::size_t i = 0; i < map.size(); ++i) {
            if (!formalps[i]) continue;
            if (map[i].formalPart) {
                given[formalps[i]] = nullptr;  // In parts
            } else if (map[i].actual) {
                given[formalps[i]] = &map[i];
            }
        }
        // The other generics can depend on the types, wherever these are in the map
        for (const Formal& formal : generics) {
            if (formal.kind != Formal::TYPE) continue;
            const auto it = given.find(&formal);
            if (it == given.end() || !it->second) {
                error(flp, "no actual for the generic type '" + formal.name + "'");
                types.types[formal.typep] = nullptr;
                continue;
            }
            Expr& actual = *it->second->actual;
            const TypeDef* const typep = bindTypeActual(actual);
            types.types[formal.typep] = typep;
            if (!typep) continue;
            // Its `=` and `/=` are generic subprograms with the default `<>` (1076-2019 6.5.3)
            for (const char* const op : {"=", "/="}) {
                for (const Declaration* const declp :
                     formal.typep->regionp->operationsOf(formal.typep, op)) {
                    if (!declp->generic) continue;
                    bindSubprogramActual(*declp, lookup(op), {op}, types, actual.flp, subprograms);
                }
            }
        }
        for (const Formal& formal : generics) {
            const auto it = given.find(&formal);
            PortAssoc* const assocp = it == given.end() ? nullptr : it->second;
            if (formal.kind == Formal::SUBPROGRAM) {
                if (assocp) {
                    Expr& actual = *assocp->actual;
                    if (actual.kind == Expr::ATTR) {
                        actual.role = Expr::ROLE_UNKNOWN;
                        continue;
                    }
                    const std::vector<std::string> names
                        = actual.kind == Expr::STRING_LIT
                              ? std::vector<std::string>{foldedName(actual.spelling)}
                              : selected(actual);
                    actual.role = Expr::ROLE_CALL;
                    actual.declp = bindSubprogramActual(*formal.declp, denote(names).decls, names,
                                                        types, actual.flp, subprograms);
                } else if (formal.defaultp) {
                    addSubprogramActual(*formal.declp, formal.defaultp, types, subprograms);
                } else if (formal.hasDefault) {
                    (void)bindSubprogramActual(*formal.declp, lookup(formal.name), {formal.name},
                                               types, flp, subprograms);
                } else {
                    error(flp, "no actual for the generic '" + formal.name + "'");
                }
            } else if (formal.kind == Formal::OBJECT) {
                if (assocp) {
                    bindActual(*assocp, formal, substitute(formal.typep, types));
                } else if (it == given.end() && !formal.hasDefault) {
                    error(flp, "no actual for the generic '" + formal.name + "'");
                }
            }
        }
        for (std::size_t i = 0; i < map.size(); ++i) {
            if (!formalps[i] || !map[i].formalPart) continue;
            bindFormalPart(map[i], *formalps[i], substitute(formalps[i]->typep, types));
        }
    }
    void addSubprogramActual(const Declaration& formal, const Declaration* const actualp,
                             TypeMap& types, std::vector<SubprogramActual>& subprograms) {
        // A call of the generic subprogram is one of its actual
        if (formal.cls == NameClass::FUNCTION) m_values.pass(*actualp, formal);
        for (std::size_t i = 0; i < formal.formals.size(); ++i) {
            const Declaration* const objectp = formal.formals[i].objectp;
            if (!objectp) continue;  // `=` of a generic type
            const Declaration* const innerp = actualp->formals[i].objectp;
            m_values.pass(*objectp, innerp ? *innerp : formal);
            if (innerp) m_values.pass(*innerp, *objectp);
        }
        types.decls[&formal] = actualp;
        subprograms.push_back({&formal, actualp});
    }
    const Declaration* bindSubprogramActual(const Declaration& formal,
                                            const DeclarationList& decls,
                                            const std::vector<std::string>& names, TypeMap& types,
                                            FileLine* const flp,
                                            std::vector<SubprogramActual>& subprograms) {
        if (decls.empty()) {
            error(flp, whyInvisible(names));
            return nullptr;
        }
        const Declaration* const actualp = conforming(decls, formal, types);
        if (actualp) {
            addSubprogramActual(formal, actualp, types, subprograms);
        } else {
            errorNoActual(flp, formal, names, types);
        }
        return actualp;
    }

    //! A new instance of a generic package, or null after a message
    Region* instantiate(PackageInstance& inst) {
        std::vector<std::string> names = inst.basePrefix;
        names.push_back(inst.baseName);
        const Denoted denoted = denote(names);
        if (denoted.decls.empty()) {
            error(inst.flp, whyInvisible(names));
            return nullptr;
        }
        const Declaration* const packagep = denoted.decls[0];
        if (denoted.regionp && denoted.regionp->isStandard()) {
            Region* const regionp = m_all.newStandardp(inst.baseName, inst.name);
            for (PortAssoc& assoc : inst.genericAssociations) {
                if (assoc.actual) bindStandardGeneric(*regionp, assoc);
            }
            return regionp;
        }
        if (packagep->cls != NameClass::PACKAGE || packagep->generics.empty()) {
            error(inst.flp, "'" + dotted(names) + "' is not a generic package");
            return nullptr;
        }
        Region* const templatep = denoted.regionp;
        if (!templatep) return nullptr;
        Region* const regionp = m_all.newRegion(inst.name, nullptr);
        inst.regionp = regionp;
        inst.templatep = templatep;
        TypeMap types;
        types.regionp = regionp;
        bindGenericMap(inst.genericAssociations, packagep->generics, types, inst.flp,
                       inst.subprogramActuals);
        // A type and its declaration refer to each other
        std::map<const Declaration*, Declaration*> typeDeclps;
        for (const TypeDef* const typep : templatep->types()) {
            types.types.emplace(typep, nullptr);
            Declaration* const copyp = m_all.newDecl(NameClass::TYPE, typep->name);
            typeDeclps.emplace(typep->declp, copyp);
            types.decls.emplace(typep->declp, copyp);
        }
        for (const TypeDef* const typep : templatep->types()) {
            if (typep->kind == TypeDef::GENERIC) continue;
            regionp->addType(substitute(typep, types));
        }
        for (const TypeDef* const typep : templatep->aliased()) {
            if (const TypeDef* const copyp = substitute(typep, types)) regionp->addAliased(copyp);
        }
        // An alias gets its target once all have a copy
        std::vector<Declaration*> copyps;
        for (const auto& entry : templatep->all()) {
            for (const Declaration* const declp : entry.second) {
                if (declp->implicit || templatep->isBorrowed(declp)) continue;
                const auto typeIt = typeDeclps.find(declp);
                Declaration* const copyp = typeIt == typeDeclps.end()
                                               ? m_all.newDecl(declp->cls, declp->name)
                                               : typeIt->second;
                *copyp = *declp;
                copyp->templatep = declp->templatep ? declp->templatep : declp;
                copyp->inp = regionp;
                copyp->typep = substitute(declp->typep, types);
                substitute(copyp->formals, types);
                substitute(copyp->generics, types);
                if (declp->generic) {
                    copyp->aliasOfp = declp;
                } else {
                    types.decls[declp] = copyp;
                }
                copyps.push_back(copyp);
            }
        }
        for (Declaration* const copyp : copyps) {
            if (copyp->aliasOfp) copyp->aliasOfp = substitute(copyp->aliasOfp, types);
            regionp->declare(copyp);
        }
        return regionp;
    }
    void bindStandardGeneric(Region& region, PortAssoc& assoc) {
        const TypeDef* typep = nullptr;
        for (const Declaration* const declp : region.declared(assoc.formal)) typep = declp->typep;
        if (typep) bind(assoc.actual, typep);
    }

    EntityInfo* entityp(const std::string& name) {
        const auto it = m_entities.find(name);
        if (it == m_entities.end()) return nullptr;
        EntityInfo& info = it->second;
        if (info.started) return &info;
        info.started = true;
        EntityUnit& unit = *info.unitp;
        const UnitScope around{*this, contextRegionp(unit), unit};
        m_regionp->declare(info.declp);
        info.declp->regionp = m_all.newRegion(unit.name, m_regionp);
        const RegionScope scope{*this, info.declp->regionp};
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
        return &info;
    }
    void bindArchitecture(Architecture& arch) {
        const EntityInfo* const infop = entityp(arch.entityName);
        if (!infop)
            return error(arch.flp, "entity '" + arch.entityName
                                       + "' was not analyzed (IEEE 1076-2008 13.5)");
        Region* const regionp = m_all.newRegion(arch.name, infop->declp->regionp);
        regionp->extendsp = infop->declp->regionp;
        arch.regionp = regionp;
        const UnitScope scope{*this, regionp, arch};
        bindContextOf(arch);
        declareLabels(arch.stmts);
        std::vector<Item> items;
        addPart(items, arch);
        addFiles(items, arch);
        addItems(items, arch.components,
                 [this](ComponentDecl& component) { declareComponent(component); });
        addInnerUses(items, arch);
        inOrder(items);
        for (const std::unique_ptr<Concurrent>& stmtp : arch.stmts) bindConcurrent(*stmtp);
        for (ConfigurationUnit& unit : m_library.configurations) {
            if (unit.entityName == arch.entityName && unit.archName == arch.name) {
                bindConfiguration(unit);
            }
        }
    }
    //! A block configuration continues the region of the architecture (12.1)
    void bindConfiguration(ConfigurationUnit& unit) {
        RegionScope scope{*this, ""};
        bindClause(unit, nullptr);
        for (ConfigBinding& binding : unit.bindings) {
            const EntityInfo* const infop = entityp(binding.entity);
            if (!infop || binding.genericMap.empty()) continue;
            RegionScope inner{*this, ""};
            // The generics and ports of the component are visible there (12.3)
            for (const Declaration* const componentp : lookup(binding.component)) {
                const auto it = m_componentRegionps.find(componentp);
                if (it == m_componentRegionps.end()) continue;
                for (const auto& entry : it->second->all()) {
                    for (const Declaration* const declp : entry.second) m_regionp->declare(declp);
                }
            }
            TypeMap types;
            bindGenericMap(binding.genericMap, infop->declp->generics, types, binding.flp,
                           binding.subprogramActuals);
        }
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

    void bindDelays(DelayClause& delays, const TypeDef* const typep, const Expr& target) {
        bind(delays.reject, m_timep);
        for (Waveform& waveform : delays.waveforms) {
            bind(waveform.after, m_timep);
            for (auto& element : waveform.more) {
                bindAssigned(element.first, typep, target);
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
        VL_RESTORER_CLEAR(m_options);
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
        bindRead(targetp, *types.begin());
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
        VL_RESTORER_CLEAR(m_options);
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
        if (unknown) {
            expr.role = Expr::ROLE_UNKNOWN;
            return;
        }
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
        makeCall(expr, *best[0]);
    }

    //! The values that one assignment with alternatives gives its target
    static void addAlternatives(const std::vector<StmtP>& body,
                                std::vector<const Expr*>& valueps) {
        for (const StmtP& stmtp : body) {
            if (stmtp->value) valueps.push_back(stmtp->value.get());
        }
    }
    void bindSelector(const ExprP& exprp) {
        VL_RESTORER_CLEAR(m_options);
        if (const TypeDef* const typep = selectorTypep(*exprp)) settle(*exprp, typep);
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
            bindAssigned(stmt.value, typep, *stmt.target);
            bindDelays(stmt.delays, typep, *stmt.target);
            break;
        }
        case Stmt::IF:
            for (auto& branch : stmt.branches) {
                bindCondition(branch.first);
                bindStatements(branch.second);
            }
            break;
        case Stmt::CASE: {
            bindSelector(stmt.selector);
            const TypeDef* const typep = stmt.selector->basep;
            for (auto& item : stmt.caseItems) {
                for (ExprP& choicep : item.first) {
                    VL_RESTORER_CLEAR(m_options);
                    if (typep) (void)bindChoice(*choicep, typep);
                }
                bindStatements(item.second);
            }
            break;
        }
        case Stmt::FOR: {
            RegionScope scope{*this, stmt.label};
            const TypeDef* typep = nullptr;
            {
                Pending pending{m_regionp};
                pending.add(stmt.loopVar);
                typep = bindRange(stmt.b, stmt.c, nullptr);
            }
            stmt.loopDeclp = declare(NameClass::CONSTANT, stmt.loopVar, stmt.flp, typep);
            if (const Declaration* const declp = stmt.c ? nullptr : takePlace(*stmt.b)) {
                m_placeLoops[stmt.loopDeclp] = declp;
            }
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
        case Stmt::RETURN:
            if (const Expr* const valuep
                = bindValue(stmt.value, m_functionp ? m_functionp->typep : nullptr)) {
                if (m_functionp) m_values.give(*m_functionp, *valuep);
            }
            break;
        case Stmt::CALL: bindProcedureCall(*stmt.value); break;
        }
    }

    //! `p(1).f => actual` and `f(p) => actual` in a map (6.5.7.1)
    void bindFormalPart(PortAssoc& assoc, const Declaration::Formal& formal,
                        const TypeDef* const typep) {
        // The prefix of a part is the port itself, that of a conversion a function or type
        const bool conversion
            = isConversionForm(assoc) && rootOf(*assoc.formalPart).text != assoc.formal;
        {
            // Its names other than the formal are those of this place
            RegionScope scope{*this, ""};
            const Declaration* const namep
                = declare(NameClass::SIGNAL, formal.name, formal.flp, typep);
            if (formal.objectp) {
                m_values.pass(*formal.objectp, *namep);
                m_values.pass(*namep, *formal.objectp);
            }
            VL_RESTORER_CLEAR(m_options);
            settle(*assoc.formalPart, nullptr);
        }
        const TypeDef* const partp = assoc.formalPart->basep;
        if (conversion) splitConversion(assoc);
        bindActual(assoc, formal, partp);
    }
    void bindPortMap(std::vector<PortAssoc>& map, const std::vector<Declaration::Formal>& ports,
                     TypeMap& types) {
        const std::vector<const Declaration::Formal*> formalps
            = formalsOf(map, ports, "port", nullptr);
        for (std::size_t i = 0; i < map.size(); ++i) {
            if (!formalps[i]) continue;
            const TypeDef* const typep = substitute(formalps[i]->typep, types);
            if (map[i].formalPart) {
                bindFormalPart(map[i], *formalps[i], typep);
            } else {
                bindActual(map[i], *formalps[i], typep);
            }
        }
    }
    //! Whether a formal is written as `f(port)`, if `f` is not a port itself
    static bool isConversionForm(const PortAssoc& assoc) {
        return assoc.formalPart && assoc.formalPart->kind == Expr::INDEX
               && assoc.formalPart->args.size() == 1;
    }
    //! Take the port that the operand of a conversion names as the formal
    static const std::string& takeOperandName(PortAssoc& assoc) {
        const Expr& root = rootOf(*assoc.formalPart->args[0]);
        assoc.formalSpelling = root.spelling;
        return assoc.formal = root.text;
    }
    static const Expr& rootOf(const Expr& name) { return name.a ? rootOf(*name.a) : name; }
    //! Take a conversion that is bound out of the formal part
    static void splitConversion(PortAssoc& assoc) {
        const Expr::Kind kind = assoc.formalPart->kind;
        if (kind != Expr::CONVERSION && kind != Expr::CALL) return;  // After an error
        assoc.conversion = std::move(assoc.formalPart);
        const Expr& operand
            = kind == Expr::CALL ? *assoc.conversion->args[0] : *assoc.conversion->a;
        if (operand.kind != Expr::NAME) assoc.formalPart = cloneExpr(operand);
    }
    static std::vector<std::string> selected(const Expr& expr) {
        if (expr.kind == Expr::SELECTED) return joined(selected(*expr.a), expr.text);
        return {expr.text};
    }

    void bindInstance(Concurrent& stmt) {
        const std::vector<std::string> names = joined(stmt.instancePrefix, stmt.instanceName);
        const Denoted denoted = denote(names);
        const Declaration* unitp = denoted.decls.empty() ? nullptr : denoted.decls[0];
        if (!stmt.entityInstantiation && !stmt.configurationInstantiation) {
            if (!unitp || unitp->cls != NameClass::COMPONENT) {
                error(stmt.flp, unitp ? "'" + stmt.instanceName + "' is not a component"
                                      : whyInvisible(names));
                unitp = nullptr;
            }
            if (unitp) stmt.componentp = unitp->componentp;
        } else {
            if (lookup(names[0]).empty()) error(stmt.flp, whyInvisible(names[0]));
            std::string name = stmt.instanceName;
            if (stmt.configurationInstantiation) {
                for (const ConfigurationUnit& unit : m_library.configurations) {
                    if (unit.name == name) name = unit.entityName;
                }
            }
            const EntityInfo* const infop = entityp(name);
            unitp = infop ? infop->declp : nullptr;
            if (!unitp && !stmt.configurationInstantiation) {
                error(stmt.flp, "entity '" + name + "' of instance '" + stmt.instanceLabel
                                    + "' was not analyzed (IEEE 1076-2008 13.5); a Verilog module"
                                      " is instantiated through a component declaration");
            }
        }
        if (unitp) {
            TypeMap types;
            bindGenericMap(stmt.genericAssociations, unitp->generics, types, stmt.flp,
                           stmt.subprogramActuals);
            bindPortMap(stmt.associations, unitp->formals, types);
            return;
        }
        // A Verilog module, whose ports have no VHDL type
        for (std::vector<PortAssoc>* const mapp :
             {&stmt.genericAssociations, &stmt.associations}) {
            for (PortAssoc& assoc : *mapp) {
                bind(assoc.actual, nullptr);
                if (!isConversionForm(assoc)) continue;
                const Denoted type = denote(*assoc.formalPart->a);
                if (type.decls.empty() || type.decls[0]->cls != NameClass::TYPE) continue;
                makeConversion(*assoc.formalPart, *type.decls[0]);
                assoc.formalPart->args.push_back(cloneExpr(*assoc.formalPart->a));
                (void)takeOperandName(assoc);
                assoc.formalPart->args.clear();
                splitConversion(assoc);
            }
        }
    }

    void bindConcurrent(Concurrent& stmt) {
        const auto bindBodyOf = [this](std::vector<std::unique_ptr<Concurrent>>& body) {
            for (const std::unique_ptr<Concurrent>& stmtp : body) bindConcurrent(*stmtp);
        };
        switch (stmt.kind) {
        case Concurrent::ASSIGN: {
            const TypeDef* const typep = bindTarget(stmt.target, {stmt.value.get()});
            bindAssigned(stmt.value, typep, *stmt.target);
            bindDelays(stmt.delays, typep, *stmt.target);
            break;
        }
        case Concurrent::COND_ASSIGN: {
            std::vector<const Expr*> valueps;
            for (auto& alternative : stmt.alternatives) valueps.push_back(alternative.first.get());
            const TypeDef* const typep = bindTarget(stmt.target, valueps);
            for (auto& alternative : stmt.alternatives) {
                bindAssigned(alternative.first, typep, *stmt.target);
                bindCondition(alternative.second);
            }
            bindDelays(stmt.delays, typep, *stmt.target);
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
            stmt.loopDeclp = declare(NameClass::CONSTANT, stmt.loopVar, stmt.flp, typep);
            if (const Declaration* const declp = stmt.hi ? nullptr : takePlace(*stmt.lo)) {
                m_placeLoops[stmt.loopDeclp] = declp;
            }
            declareLabels(stmt.body);
            declareLocal(stmt);
            bindBodyOf(stmt.body);
            break;
        }
        case Concurrent::GEN_IF:
            if (stmt.selector) bindSelector(stmt.selector);
            for (GenBranch& branch : stmt.branches) {
                bindCondition(branch.cond);
                for (ExprP& choicep : branch.choices) {
                    VL_RESTORER_CLEAR(m_options);
                    if (stmt.selector->basep) (void)bindChoice(*choicep, stmt.selector->basep);
                }
                const RegionScope outer{*this, stmt.label};
                Region* const regionp = m_all.newRegion(branch.label, m_regionp);
                if (!branch.label.empty()) {
                    declare(NameClass::LABEL, branch.label, stmt.flp)->regionp = regionp;
                }
                const RegionScope scope{*this, regionp};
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
                bindGenericMap(stmt.genericAssociations, decl.generics, types, stmt.flp,
                               stmt.subprogramActuals);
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

    //! Libraries are not a namespace here, so a second unit of a name is an error
    static void duplicate(const char* const what, const std::string& name, FileLine* const flp) {
        flp->v3error("Duplicate VHDL " + std::string{what} + ": '" + name + "'.");
    }
    //! What the name of a primary unit denotes in its library
    Declaration* declareUnit(const NameClass cls, const std::string& name, FileLine* const flp) {
        Declaration* const declp = m_all.newDecl(cls, name);
        declp->flp = flp;
        m_unitsp->declare(declp);
        return declp;
    }
    PackageInfo& addPackage(const std::string& name, FileLine* const flp) {
        PackageInfo& info = m_packages[name];
        if (!info.declp) info.declp = declareUnit(NameClass::PACKAGE, name, flp);
        return info;
    }

    //! The ports and generics of a component are those of the entities that it can stand for
    void passComponent(const Declaration& component) {
        std::set<std::string> names{component.name};
        for (const ConfigurationUnit& unit : m_library.configurations) {
            for (const ConfigBinding& binding : unit.bindings) {
                if (binding.component == component.name) names.insert(binding.entity);
            }
        }
        const auto pass = [&](const std::vector<Declaration::Formal>& inner,
                              const std::vector<Declaration::Formal>& outer) {
            for (const Declaration::Formal& a : inner) {
                for (const Declaration::Formal& b : outer) {
                    if (a.name != b.name || !a.objectp || !b.objectp) continue;
                    m_values.pass(*a.objectp, *b.objectp);
                    m_values.pass(*b.objectp, *a.objectp);
                }
            }
        };
        for (const std::string& name : names) {
            const auto it = m_entities.find(name);
            if (it == m_entities.end()) continue;
            pass(component.formals, it->second.declp->formals);
            pass(component.generics, it->second.declp->generics);
        }
    }

public:
    Binder(DesignLibrary& library, Declarations& all, Metavalues& values)
        : m_library{library}
        , m_all{all}
        , m_values{values} {
        for (ContextUnit& context : library.contexts) {
            if (!m_contexts.emplace(context.name, &context).second)
                duplicate("context", context.name, context.flp);
        }
        for (EntityUnit& unit : library.entities) {
            EntityInfo& info = m_entities[unit.name];
            if (info.declp) {
                duplicate("entity", unit.spelling, unit.flp);
                continue;
            }
            info.unitp = &unit;
            info.declp = declareUnit(NameClass::NONE, unit.name, unit.flp);
        }
        std::set<std::string> bodies;
        for (PackageUnit& unit : library.packages) {
            if (unit.isBody) {
                if (!bodies.insert(unit.name).second)
                    duplicate("package body", unit.spelling, unit.flp);
            } else if (m_packages.count(unit.name)) {
                duplicate("package", unit.spelling, unit.flp);
            } else {
                addPackage(unit.name, unit.flp).unitp = &unit;
            }
        }
        for (PackageInstance& inst : library.packageInstances) {
            if (inst.inner) continue;
            if (m_packages.count(inst.name)) {
                duplicate("package", inst.spelling, inst.flp);
            } else {
                addPackage(inst.name, inst.flp).instancep = &inst;
            }
        }
    }
    void bindAll() {
        for (ContextUnit& context : m_library.contexts) (void)regionOf(context);
        for (auto& entry : m_packages) (void)declarePackage(entry.second);
        for (PackageUnit& unit : m_library.packages) {
            if (unit.isBody) bindPackageBody(unit);
        }
        for (EntityUnit& unit : m_library.entities) {
            const EntityInfo* const infop = entityp(unit.name);
            if (infop->unitp != &unit) continue;
            const UnitScope scope{*this, m_all.newRegion("", infop->declp->regionp), unit};
            for (const std::unique_ptr<Concurrent>& stmtp : unit.stmts) bindConcurrent(*stmtp);
        }
        for (Architecture& arch : m_library.archs) bindArchitecture(arch);
        for (const auto& entry : m_componentRegionps) passComponent(*entry.first);
        for (const auto& entry : m_places) rangeMatters(entry.second.first, entry.second.second);
        UINFO(1, "BIND count " << m_bound << " expressions bound, " << m_unknown << " unknown, "
                               << m_reported.size() << " messages");
    }
};

}  // namespace

void rewriteCall(Expr& expr, const Declaration& decl) {
    const Declaration& target = *decl.targetp();
    if (expr.kind == Expr::UNARY || expr.kind == Expr::BINARY) {
        expr.args.push_back(std::move(expr.a));
        if (expr.b) expr.args.push_back(std::move(expr.b));
    } else if (expr.a) {
        expr.spelling = expr.a->spelling;
        expr.a.reset();
    }
    expr.kind = Expr::CALL;
    expr.role = Expr::ROLE_CALL;
    expr.declp = &decl;
    // A standard function that is another name of one lowers as that one
    expr.text = target.implementation.empty() ? target.name : target.implementation;
    expr.prefix.clear();
    if (!target.standard || !isOperatorName(target.name)) return;
    expr.kind = expr.args.size() == 1 ? Expr::UNARY : Expr::BINARY;
    expr.a = std::move(expr.args[0]);
    if (expr.args.size() > 1) expr.b = std::move(expr.args[1]);
    expr.args.clear();
}

bool physicalValue(const Expr& expr, int64_t& out) {
    if (!expr.declp || expr.declp->cls != NameClass::UNIT) return false;
    const int64_t factor = expr.declp->targetp()->factor;
    // An integer literal stays exact, which a double does not beyond 2**53
    const int64_t count = expr.intValue;
    if (count > 0 && expr.realValue == static_cast<double>(count)
        && count <= std::numeric_limits<int64_t>::max() / factor) {
        out = count * factor;
        return true;
    }
    out = std::llround(expr.realValue * static_cast<double>(factor));
    return true;
}

//######################################################################
// Metavalues

//! Whether a value of this type can have metavalues
bool Metavalues::canHold(const TypeDef* typep) {
    if (!typep) return true;
    switch (typep->kind) {
    case TypeDef::ACCESS:
    case TypeDef::ARRAY: return canHold(typep->elementp);
    case TypeDef::RECORD:
        return std::any_of(typep->fields.begin(), typep->fields.end(),
                           [](const auto& field) { return canHold(field.second); });
    case TypeDef::ENUM: return !typep->flp && typep->name == "std_ulogic";
    case TypeDef::GENERIC: return true;
    default: return false;
    }
}
//! An element of a record type. An instance of a generic package has that of the package.
static Metavalues::Carrier fieldOf(const TypeDef* typep, const std::size_t index) {
    const Declaration* const templatep = typep->declp ? typep->declp->templatep : nullptr;
    if (templatep && templatep->typep) typep = templatep->typep;
    return &typep->fields[index];
}

Metavalues::Carrier Metavalues::carrierOf(const Declaration& decl) {
    const Declaration* declp = decl.isSubprogram() ? decl.targetp() : &decl;
    if (declp->templatep) declp = declp->templatep;
    if (declp->deferredp) declp = declp->deferredp;
    return declp;
}

//! Call `func` with each carrier whose value an expression passes on, or none and what the value
//! holds. An operator that computes gives '0', '1' or 'X', never a '-'.
template <typename T_Func>
void Metavalues::parts(const Expr& expr, const T_Func& func) const {
    if (expr.basep && !canHold(expr.basep)) return;
    const auto part = [&](const ExprP& partp) {
        if (partp) parts(*partp, func);
    };
    switch (expr.kind) {
    case Expr::CHAR_LIT:
    case Expr::BITS_LIT:
    case Expr::STRING_LIT: {
        const std::string text = expr.kind == Expr::CHAR_LIT   ? std::string(1, expr.charValue)
                                 : expr.kind == Expr::BITS_LIT ? expr.bits
                                                               : expr.spelling;
        const bool dontCare = text.find('-') != std::string::npos;
        const bool unknown = text.find_first_of("UXWZuxwz") != std::string::npos;
        func(nullptr, (dontCare ? DONT_CARE : 0) | (unknown ? UNKNOWN : 0));
        return;
    }
    case Expr::NAME: {
        if (!expr.declp || !expr.declp->isObject()) return func(nullptr, ANY);
        const auto it = m_aliases.find(expr.declp);
        if (it != m_aliases.end()) return parts(*it->second, func);
        return func(carrierOf(*expr.declp), 0);
    }
    case Expr::SELECTED: {
        const TypeDef* const typep = expr.a->basep;
        if (!typep || typep->kind != TypeDef::RECORD) return part(expr.a);
        const std::size_t index = typep->fieldIndex(expr.text);
        if (index < typep->fields.size()) func(fieldOf(typep, index), 0);
        return;
    }
    case Expr::CALL: {
        if (!expr.declp) return func(nullptr, ANY);
        if (!expr.declp->targetp()->standard) return func(carrierOf(*expr.declp), 0);
        // One of a standard package, which may pass on what it is given, except these
        if (expr.text.compare(0, 4, "to_x") == 0 || expr.text.compare(0, 5, "to_01") == 0
            || expr.text.compare(0, 5, "to_ux") == 0) {
            return;
        }
        for (const ExprP& argp : expr.args) part(argp);
        return;
    }
    case Expr::AGG_POSITIONAL:
    case Expr::AGG_NAMED:
        for (const ExprP& argp : expr.args) part(argp);
        return;
    case Expr::BINARY: {
        static const std::set<std::string> shifts{"rol", "ror", "sla", "sll", "sra", "srl"};
        if (expr.text == "&" || shifts.count(expr.text)) part(expr.a);
        if (expr.text == "&") part(expr.b);
        return;
    }
    case Expr::ATTR:
        // A user-defined one, or of a signal. The others give a value of the type.
        if (expr.declp && expr.declp->isObject()) return func(carrierOf(*expr.declp), 0);
        if (!expr.args.empty() || !expr.a || expr.a->role == Expr::ROLE_TYPE) {
            return func(nullptr, ANY);
        }
        return part(expr.a);
    case Expr::PAREN:
    case Expr::QUAL:
    case Expr::CONVERSION:
    case Expr::INDEX:
    case Expr::SLICE:
    case Expr::AGG_OTHERS: return part(expr.a);
    case Expr::UNARY:
    case Expr::UNAFFECTED: return;
    default: return func(nullptr, ANY);
    }
}

uint8_t Metavalues::heldBy(const Carrier carrier) const {
    const auto it = m_held.find(carrier);
    return it == m_held.end() ? 0 : it->second;
}
uint8_t Metavalues::of(const Expr& expr) const {
    uint8_t held = 0;
    parts(expr, [&](const Carrier carrier, const uint8_t literal) {
        held |= carrier ? heldBy(carrier) | heldBy(anywhere()) : literal;
    });
    return held;
}
uint8_t Metavalues::ofType(const TypeDef* typep) const {
    while (typep && typep->kind == TypeDef::ARRAY) typep = typep->elementp;
    uint8_t held = 0;
    if (!typep || typep->kind != TypeDef::RECORD) return held;
    for (std::size_t i = 0; i < typep->fields.size(); ++i) {
        held |= heldBy(fieldOf(typep, i)) | ofType(typep->fields[i].second);
    }
    return held;
}
uint8_t Metavalues::of(const Declaration& decl) const {
    return heldBy(carrierOf(decl)) | heldBy(anywhere()) | ofType(decl.typep);
}

//! What an element of a record holds is not in what the record holds, so a value of the one cannot
//! be given to the other
static bool sameParts(const TypeDef* ap, const TypeDef* bp) {
    const auto elementOf = [](const TypeDef* typep) {
        while (typep && typep->elementp && typep->kind != TypeDef::FILE) typep = typep->elementp;
        return typep;
    };
    ap = elementOf(ap);
    bp = elementOf(bp);
    if (!ap || !bp || ap->kind == TypeDef::GENERIC || bp->kind == TypeDef::GENERIC) return true;
    return (ap->kind == TypeDef::RECORD) == (bp->kind == TypeDef::RECORD);
}
void Metavalues::give(const Declaration& to, const Expr& value) {
    UASSERT_OBJ(sameParts(to.typep, value.basep), value.flp,
                "Value of a part of '" << to.name << "'");
    give(carrierOf(to), value);
}
void Metavalues::give(const Carrier to, const Expr& value) {
    parts(value, [&](const Carrier from, const uint8_t literal) {
        if (from) {
            m_next[from].push_back(to);
        } else if (literal) {
            m_held[to] |= literal;
        }
    });
}
void Metavalues::give(const TypeDef& record, const std::size_t field, const Expr& value) {
    give(fieldOf(&record, field), value);
}
void Metavalues::assign(const Expr& target, const Expr& value) {
    parts(target, [&](const Carrier to, uint8_t) { give(to ? to : anywhere(), value); });
    if (!target.basep || target.basep->kind != TypeDef::RECORD) return;
    if (target.kind != Expr::AGG_POSITIONAL && target.kind != Expr::AGG_NAMED) return;
    // The elements of the value go to the objects in the aggregate
    for (std::size_t i = 0; i < target.args.size(); ++i) {
        std::size_t field = i;
        if (!target.choices[i].empty())
            field = target.basep->fieldIndex(target.choices[i][0]->text);
        if (field >= target.basep->fields.size()) continue;
        parts(*target.args[i], [&](const Carrier to, uint8_t) {
            m_next[fieldOf(target.basep, field)].push_back(to ? to : anywhere());
        });
    }
}
void Metavalues::assign(const Expr& target, const Declaration& from) {
    UASSERT_OBJ(sameParts(target.basep, from.typep), target.flp,
                "Value of a part of '" << from.name << "'");
    parts(target, [&](const Carrier to, uint8_t) {
        m_next[carrierOf(from)].push_back(to ? to : anywhere());
    });
}
void Metavalues::assignUnknown(const Expr& target) {
    parts(target, [&](const Carrier to, uint8_t) { m_held[to ? to : anywhere()] = ANY; });
}

void Metavalues::spread() {
    std::vector<Carrier> changed;
    for (const auto& entry : m_held) changed.push_back(entry.first);
    while (!changed.empty()) {
        const Carrier from = changed.back();
        changed.pop_back();
        const uint8_t held = m_held[from];
        for (const Carrier to : m_next[from]) {
            uint8_t& known = m_held[to];
            if ((known | held) == known) continue;
            known |= held;
            changed.push_back(to);
        }
    }
    m_next.clear();
}

void bindDesign(DesignLibrary& library) {
    library.declarations = std::make_shared<Declarations>();
    const auto metavaluesp = std::make_shared<Metavalues>();
    Binder{library, *library.declarations, *metavaluesp}.bindAll();
    metavaluesp->spread();
    library.metavalues = metavaluesp;
}

}  // namespace vhdlnative
