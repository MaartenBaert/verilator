// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL-specific checks after V3LinkCells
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

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlLink.h"

#include "V3Ast.h"
#include "V3Global.h"
#include "V3String.h"
#include "V3SymTable.h"

#include <map>
#include <set>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace {

//! The port of a component that a pin of a Verilog module connects
struct ComponentPort final {
    FileLine* flp;  // Declaration of the port
    std::string what;  // Its name for a message
    VDirection direction;  // Its mode
    int width;  // Its number of bits
    bool isReal;
};
//! By the location of the pin, which is one of its own and stays when a module is cloned
std::map<const FileLine*, ComponentPort> s_componentPorts;
//! The generics of the component, by the location of the instance, in the same way
std::map<const FileLine*, std::vector<V3VhdlLink::ComponentGeneric>> s_componentGenerics;

//! How VHDL writes each name, by the location of the declaration and the name in lower case
std::map<std::string, std::string> s_spellings;
std::string spellingKey(const FileLine* flp, const std::string& name) {
    return flp->asciiLineCol() + ' ' + flp->filename() + ' ' + name;
}
//! What a name in the scope of an instance stands for
struct Found final {
    const FileLine* flp;  // Its declaration
    bool isObject;  // The symbol table has it
    bool isLabel;  // A label of VHDL, which only a path can start with
};
//! What the entity and the architecture of each module declare, with an object or not
std::map<std::string, std::map<std::string, Found>> s_declared;
//! By the location of the instance, which is one of its own and stays when a module is cloned
std::map<const FileLine*, V3VhdlLink::Boundary> s_boundaries;

//! For each module of VHDL, by origName, the variables whose type Verilog does not have, with what
//! to say about them
std::map<std::string, std::map<std::string, std::string>> s_types;

//! For each module of VHDL, by origName, the inputs with a default, and whether that is known.
//! None of a stand-in of V3VhdlGenerics is.
std::map<std::string, std::map<std::string, bool>> s_defaults;

//! What to report for each entity without a module, by name
std::map<std::string, std::string> s_absent;

//! Report a port or generic of a component that does not fit the Verilog module
void misfit(FileLine* flp, const std::string& what, const std::string& problem,
            const std::string& kind, const AstVar* varp) {
    flp->v3error("VHDL: " << what << ' ' << problem << " in the Verilog module\n"
                          << flp->warnContextPrimary() << '\n'
                          << varp->warnOther() << "... Location of " << kind << ' '
                          << varp->prettyNameQ() << " of the module\n"
                          << varp->warnContextSecondary());
}

std::string bits(int width) { return std::to_string(width) + (width == 1 ? " bit" : " bits"); }

//! Check that a parameter with a type of its own can have the value of a generic
void checkGeneric(const V3VhdlLink::ComponentGeneric& generic, const AstVar* varp) {
    const AstNodeDType* const dtypep = varp->dtypep()->skipRefp();
    using Generic = V3VhdlLink::ComponentGeneric;
    static const std::map<Generic::Kind, const char*> kinds{{Generic::NUMBER, "number"},
                                                            {Generic::VECTOR, "vector"},
                                                            {Generic::STRING, "string"},
                                                            {Generic::REAL, "real"}};
    const bool isString = generic.kind == Generic::STRING;
    const bool isReal = generic.kind == Generic::REAL;
    const bool fits = (dtypep->isIntegralOrPacked() && !isReal)
                      || (dtypep->isDouble() && (isReal || generic.kind == Generic::NUMBER))
                      || (dtypep->isString() && isString);
    std::string problem;
    if (!fits) {
        problem
            = "is a "s + kinds.at(generic.kind) + ", but of type " + dtypep->prettyDTypeNameQ();
    } else if (dtypep->isIntegralOrPacked()
               && generic.kind != Generic::NUMBER
               // As in Verilog, a string is filled up with zeros on the left
               && !(isString && generic.width < dtypep->width())
               && generic.width != dtypep->width()) {
        problem = "has " + bits(generic.width) + ", but " + std::to_string(dtypep->width());
    } else if (dtypep->isString() && generic.hasNul) {
        problem = "has a NUL character, which a string cannot have";
    }
    if (!problem.empty()) misfit(generic.flp, generic.what, problem, "parameter", varp);
}

//! Finds the names that an instance connects, in any case where one side is VHDL. These are the
//! names that `.*` stands for in an instance of an entity, and all names in an instance that a
//! bind puts into an entity.
class NameFinder final : public VNVisitor {
    // TYPES
    //! A name to find
    struct Wanted final {
        AstParseRef* refp;
        std::string text;  // As written, or as the port that `.*` connects is declared
        bool anyCase;  // It is a name of VHDL, and no extended identifier
        bool inPath;  // More names follow it, as in a hierarchical name
        std::set<std::string> iterators;  // Of the array methods around it
        std::map<std::string, Found> found;  // By the name in the symbol table
    };

    // STATE
    AstCell* const m_cellp;  // The instance
    V3VhdlLink::Boundary m_boundary;  // What that has to do with VHDL
    std::multimap<std::string, Wanted> m_wanted;  // By the text in lower case
    std::set<const AstParseRef*> m_starps;  // What `.*` connects to an entity
    bool m_later = false;  // Below a dot, on the right: a name that is looked up in what is before
    bool m_inPath = false;  // Below a dot, on the left
    std::set<std::string> m_iterators;  // Of the array methods around it, which hide other names

    // METHODS
    static bool isExtended(const std::string& name) {
        return V3VhdlLink::identifier(name)[0] == '\\';
    }
    //! What the module around the instance declares, if that is of VHDL
    const std::map<std::string, Found>& declaredAround() const {
        const AstNode* modp = m_cellp;
        while (!VN_IS(modp, NodeModule)) modp = modp->backp();
        return s_declared[VN_AS(modp, NodeModule)->origName()];
    }
    //! A name as the declaration writes it, but without the backslashes of VHDL
    static std::string declaredText(const FileLine* flp, const std::string& name, bool vhdl) {
        const std::string text = V3VhdlLink::identifier(name);
        if (!vhdl) return text;
        const auto it = s_spellings.find(spellingKey(flp, text));
        return V3VhdlLink::literal(it == s_spellings.end() ? text : it->second);
    }
    void want(AstParseRef* refp, const std::string& text, bool anyCase) {
        m_wanted.emplace(VString::downcase(text),
                         Wanted{refp, text, anyCase, m_inPath, m_iterators, {}});
    }
    void wantAll() {
        if (m_boundary.instance.flp) {
            std::map<std::string, const AstVar*> portps;
            for (const AstNode* np = m_cellp->modp()->stmtsp(); np; np = np->nextp()) {
                const AstVar* const varp = VN_CAST(np, Var);
                if (varp && varp->isIO()) portps.emplace(varp->name(), varp);
            }
            for (const AstPin* pinp = m_cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
                // V3LinkCells makes the pins of `.*`, and gives these no number
                if (!pinp->svImplicit() || pinp->pinNum()) continue;
                const auto it = portps.find(pinp->name());
                AstParseRef* const refp = VN_CAST(pinp->exprp(), ParseRef);
                if (it == portps.end() || !refp) continue;
                want(refp, declaredText(it->second->fileline(), it->first, true),
                     !isExtended(it->first));
                m_starps.insert(refp);
            }
        }
        if (m_boundary.bound.flp) iterateChildren(m_cellp);
    }
    //! Compare something in the symbol table of a scope with all names
    void consider(const std::string& name, const Found& found, bool vhdl) {
        const bool anyCase = vhdl && !isExtended(name);
        const std::string identifier = V3VhdlLink::identifier(name);
        const std::string text = vhdl ? V3VhdlLink::literal(identifier) : identifier;
        const auto range = m_wanted.equal_range(VString::downcase(text));
        for (auto it = range.first; it != range.second; ++it) {
            Wanted& wanted = it->second;
            if (anyCase || wanted.anyCase || text == wanted.text) {
                wanted.found.emplace(name, found);
            }
        }
    }
    void consider(const std::string& name, const VSymEnt* symp, bool vhdl) {
        const AstNode* const nodep = symp->nodep();
        if (!VN_IS(nodep, Var) && !VN_IS(nodep, EnumItem)) return;
        consider(name, Found{nodep->fileline(), true, false}, vhdl);
    }
    //! What the symbol table calls something that a scope has for a name, or empty if it cannot be
    //! connected
    static std::string objectOf(const Wanted& wanted, const VSymEnt* scopep) {
        const auto& found = *wanted.found.begin();
        if (found.second.isObject) return found.first;
        if (!found.second.isLabel || !wanted.inPath) return "";
        // An instance does not always have the name of its label, as a block may have that label
        // too
        for (const auto& entry : *scopep) {
            const AstCell* const cellp = VN_CAST(entry.second->nodep(), Cell);
            if (cellp && cellp->fileline()->equalFirstLineCol(*found.second.flp)) {
                return entry.first;
            }
        }
        return "";
    }
    void ambiguous(const Wanted& wanted, bool vhdl) const {
        std::string list;
        std::size_t left = wanted.found.size();
        for (const auto& found : wanted.found) {
            const std::string text = declaredText(found.second.flp, found.first, vhdl);
            list += "'" + (vhdl && isExtended(found.first) ? '\\' + text + '\\' : text) + "'";
            if (--left) list += left == 1 ? " or " : ", ";
        }
        const std::string what
            = vhdl ? "'" + wanted.text + "' of VHDL entity '" + m_boundary.bound.entity + "'"
                   : "the signal for port '" + wanted.text + "' of VHDL entity '"
                         + m_boundary.instance.entity + "' in .*";
        wanted.refp->v3error("VHDL: " << what << " may be " << list
                                      << ", which differ at most in case; "
                                      << (vhdl ? "rename one of them." : "connect it by name."));
    }
    //! Remove an expression after an error, so that V3LinkDot does not report it too
    void drop(const Wanted& wanted) {
        AstNode* exprp = wanted.refp;
        while (VN_IS(exprp->backp(), NodeExpr)) exprp = exprp->backp();
        if (!exprp->backp()) return;  // Another name in it has replaced it already
        exprp->replaceWith(new AstConst{exprp->fileline(), AstConst::BitFalse{}});
        pushDeletep(exprp);
    }
    //! Refuse the paths that start with the name of the entity around the instance. V3LinkDot
    //! only knows the names of modules, and those of an entity with generics have others.
    void refuseEntity() {
        const auto range = m_wanted.equal_range(VString::downcase(m_boundary.bound.entity));
        for (auto it = range.first; it != range.second;) {
            const Wanted& wanted = it->second;
            if (!wanted.inPath) {
                ++it;
                continue;
            }
            wanted.refp->v3error("VHDL: a path in a bind to VHDL entity '"
                                 << m_boundary.bound.entity
                                 << "' cannot start with its name; leave '" << wanted.text
                                 << ".' out.");
            drop(wanted);
            it = m_wanted.erase(it);
        }
    }
    //! The inputs with a default for which `.*` finds nothing are open (IEEE 1800-2023 23.3.2.4)
    void leaveOpen() {
        const auto it = s_defaults.find(m_cellp->modp()->origName());
        if (it == s_defaults.end()) return;
        for (const auto& entry : m_wanted) {
            AstParseRef* const refp = entry.second.refp;
            if (!m_starps.count(refp)) continue;
            if (it->second.count(VN_AS(refp->backp(), Pin)->name())) {
                pushDeletep(refp->unlinkFrBack());
            }
        }
    }
    //! Use what a scope has for the names, and forget these
    void take(const VSymEnt* scopep, bool vhdl) {
        for (auto it = m_wanted.begin(); it != m_wanted.end();) {
            const Wanted& wanted = it->second;
            if (wanted.found.empty()) {
                ++it;
                continue;
            }
            const auto& found = *wanted.found.begin();
            const std::string declared = declaredText(found.second.flp, found.first, vhdl);
            const std::string object = objectOf(wanted, scopep);
            const bool captured = wanted.iterators.count(object);
            if (wanted.found.size() > 1) {
                ambiguous(wanted, vhdl);
            } else if (captured) {
                wanted.refp->v3error("VHDL: a bind cannot connect '"
                                     << wanted.text << "' of VHDL entity '"
                                     << m_boundary.bound.entity << "' in this 'with', as '"
                                     << V3VhdlLink::literal(V3VhdlLink::identifier(object))
                                     << "' there is the iterator; rename that.");
            } else if (object.empty()) {
                wanted.refp->v3error("VHDL: a bind cannot connect '"
                                     << wanted.text << "' of VHDL entity '"
                                     << m_boundary.bound.entity
                                     << "', as only ports, and signals and variables of the"
                                        " architecture and its instances, are in the model;"
                                        " connect one of these.");
            } else if (vhdl) {
                m_boundary.bound.spellings.add(wanted.text, declared);
            } else {  // VHDL declares the port that this name in Verilog is for
                m_boundary.instance.spellings.add(declared, wanted.text);
            }
            if (!object.empty() && !captured) {
                wanted.refp->name(object);
            } else {
                drop(wanted);
            }
            it = m_wanted.erase(it);
        }
    }

    // VISITORS
    void visit(AstParseRef* nodep) override {
        if (!m_later && !m_starps.count(nodep) && !m_iterators.count(nodep->name())) {
            want(nodep, V3VhdlLink::identifier(nodep->name()), false);
        }
        iterateOthers(nodep);
    }
    void visit(AstDot* nodep) override {
        {
            VL_RESTORER(m_inPath);
            m_inPath = true;
            iterate(nodep->lhsp());
        }
        VL_RESTORER(m_later);
        m_later = true;
        iterate(nodep->rhsp());
    }
    // The first operand continues the path. The parser makes a dot for the call of a method.
    void visit(AstNodePreSel* nodep) override {
        iterate(nodep->fromp());
        VL_RESTORER(m_later);
        VL_RESTORER(m_inPath);
        m_later = m_inPath = false;
        iterate(nodep->rhsp());
        iterateNull(nodep->thsp());
    }
    // V3LinkDot has made this from the `with` of an array method. It has a scope of its own, which
    // only has the iterator. In a call of `randomize` that is the class, not known yet.
    void visit(AstWith* nodep) override {
        const std::string& iterator = nodep->valueArgRefp()->name();
        if (iterator == "__Vrandwith_obj") {
            nodep->v3error("VHDL: a bind cannot connect the result of 'randomize() with' to an"
                           " instance in VHDL entity '"
                           << m_boundary.bound.entity << "'; assign it to a variable first.");
            return;
        }
        VL_RESTORER_COPY(m_iterators);
        m_iterators.insert(iterator);
        iterateAndNextNull(nodep->exprp());
    }
    void visit(AstNode* nodep) override { iterateOthers(nodep); }
    void iterateOthers(AstNode* nodep) {
        VL_RESTORER(m_later);
        VL_RESTORER(m_inPath);
        m_later = m_inPath = false;
        iterateChildren(nodep);
    }

public:
    // CONSTRUCTORS
    NameFinder(AstCell* cellp, const V3VhdlLink::Boundary& boundary)
        : m_cellp{cellp}
        , m_boundary{boundary} {
        wantAll();
    }
    ~NameFinder() = default;

    // METHODS
    //! Report a bound instance with the name of something else in the entity, as a path that
    //! starts with this could mean both
    void checkInstance() const {
        if (!m_boundary.bound.flp) return;
        const std::string name = V3VhdlLink::identifier(m_cellp->origName());
        for (const auto& entry : declaredAround()) {
            const std::string declared = V3VhdlLink::literal(V3VhdlLink::identifier(entry.first));
            if (isExtended(entry.first) ? declared != name : declared != VString::downcase(name)) {
                continue;
            }
            m_cellp->v3error("VHDL: a bind cannot add instance '"
                             << name << "' to VHDL entity '" << m_boundary.bound.entity
                             << "', which declares '"
                             << declaredText(entry.second.flp, entry.first, true)
                             << "' itself; rename the instance.\n"
                             << m_cellp->warnContextPrimary() << '\n'
                             << entry.second.flp->warnOther() << "... Location of that\n"
                             << entry.second.flp->warnContextSecondary());
            return;
        }
    }
    //! Look in the scopes as V3LinkDot does, from the innermost one on
    void find(const VSymEnt* scopep) {
        bool vhdl = m_boundary.bound.flp;  // Only the module that has the instance can be
        for (; scopep && !m_wanted.empty(); scopep = scopep->fallbackp()) {
            for (const auto& entry : *scopep) {
                if (entry.second->wildImported()) continue;  // Depends on earlier lookups
                consider(entry.first, entry.second, vhdl);
            }
            if (vhdl) {
                for (const auto& entry : declaredAround()) {
                    consider(entry.first, entry.second, true);
                }
            }
            take(scopep, vhdl);
            if (vhdl) refuseEntity();
            for (const VSymEnt* const packagep : scopep->wildImportps()) {
                for (const auto& entry : *packagep) {
                    if (!entry.second->exported()) continue;
                    consider(entry.first, entry.second, false);
                }
            }
            take(scopep, false);
            vhdl = false;
        }
        leaveOpen();
    }
    void warn() const {
        for (const V3VhdlLink::Boundary::Use* const usep :
             {&m_boundary.instance, &m_boundary.bound}) {
            if (!usep->flp) continue;
            usep->spellings.warn(usep->flp, usep->what, "VHDL entity '" + usep->entity + "'");
        }
    }
};

}  // namespace

void V3VhdlLink::Spellings::add(const std::string& written, const std::string& declared) {
    if (written == declared) return;
    const std::string item = "'" + written + "' for '" + declared + "'";
    if (m_list.find(item) != std::string::npos) return;
    m_list += (m_list.empty() ? "" : ", ") + item;
}

std::string V3VhdlLink::Spellings::message(const std::string& what,
                                           const std::string& where) const {
    if (m_list.empty()) return "";
    return what + " does not write all names as " + where + " does: " + m_list
           + ". Other tools may not find these.";
}

void V3VhdlLink::Spellings::warn(FileLine* flp, const std::string& what,
                                 const std::string& where) const {
    if (!m_list.empty()) flp->v3warn(VHDLCASE, message(what, where));
}

std::string V3VhdlLink::identifier(const std::string& name) {
    const std::string encoded = VName::dehash(name);
    std::string result;
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        if (encoded.compare(i, 3, "__0") == 0 && i + 5 <= encoded.size()
            && std::isxdigit(encoded[i + 3]) && std::isxdigit(encoded[i + 4])) {
            result += static_cast<char>(std::stoi(encoded.substr(i + 3, 2), nullptr, 16));
            i += 4;
        } else {
            result += encoded[i];
        }
    }
    return result;
}

std::string V3VhdlLink::literal(const std::string& name) {
    if (name[0] != '\\') return name;
    std::string result;
    for (std::size_t i = 1; i + 1 < name.size(); ++i) {
        result += name[i];
        if (name[i] == '\\') ++i;  // Doubled
    }
    return result;
}

void V3VhdlLink::addSpelling(const FileLine* flp, const std::string& name,
                             const std::string& spelling) {
    if (spelling != name) s_spellings.emplace(spellingKey(flp, name), spelling);
}

void V3VhdlLink::addDeclared(const std::string& module, const std::string& name,
                             const FileLine* flp, bool isLabel) {
    s_declared[module].emplace(name, Found{flp, false, isLabel});
}

void V3VhdlLink::addTypes(const std::string& module,
                          const std::map<std::string, std::string>& types) {
    s_types.emplace(module, types);
}

bool V3VhdlLink::isForType(const AstNode* refp) {
    for (const AstNode* nodep = refp->aboveLoopp(); nodep; nodep = nodep->aboveLoopp()) {
        if (VN_IS(nodep, AttrOf) || VN_IS(nodep, NodeDType)) return true;
    }
    return false;
}

void V3VhdlLink::checkTypes(bool beforeParam) {
    std::map<const AstVar*, std::string> varps;
    std::vector<AstNode*> verilogps;  // What is written in Verilog
    for (AstNodeModule* const modp : v3Global.rootp()->modulespList()) {
        if (modp->dead() || modp->parameterizedTemplate()) continue;
        const auto it = s_types.find(modp->origName());
        if (it == s_types.end()) {
            verilogps.push_back(modp);
            continue;
        }
        modp->foreach([&](const AstVar* varp) {
            const auto typeIt = it->second.find(varp->name());
            if (typeIt != it->second.end()) varps.emplace(varp, typeIt->second);
        });
        modp->foreach([&](AstCell* cellp) {
            const auto boundaryIt = s_boundaries.find(cellp->fileline());
            if (boundaryIt != s_boundaries.end() && boundaryIt->second.bound.flp) {
                verilogps.push_back(cellp);
            }
        });
    }
    if (varps.empty()) return;
    const auto check = [&](const AstNode* nodep, const AstVar* varp) {
        const auto it = varps.find(varp);
        if (it == varps.end() || (beforeParam && !isForType(nodep))) return;
        nodep->v3error("VHDL: " << varp->prettyNameQ() << ' ' << it->second << ".\n"
                                << nodep->warnContextPrimary() << '\n'
                                << varp->warnOther() << "... Location of the declaration\n"
                                << varp->warnContextSecondary());
    };
    for (AstNode* const nodep : verilogps) {
        nodep->foreach([&](const AstNodeVarRef* refp) { check(refp, refp->varp()); });
        nodep->foreach([&](const AstPin* pinp) {
            if (pinp->exprp()) check(pinp, pinp->modVarp());
        });
    }
}

void V3VhdlLink::addDefault(const std::string& module, AstVar* varp,
                            const std::shared_ptr<V3Number>& valuep) {
    s_defaults[module][varp->name()] = valuep != nullptr;
    // V3LinkCells accepts an input without a connection if it has a value. link() removes one that
    // is not known.
    FileLine* const flp = varp->fileline();
    AstConst* const constp
        = valuep ? new AstConst{flp, *valuep} : new AstConst{flp, AstConst::BitFalse{}};
    if (valuep) {
        constp->dtypep(varp->dtypep());
        constp->num().isSigned(varp->dtypep()->isSigned());
    }
    varp->valuep(constp);
}

bool V3VhdlLink::hasDefaults(const AstNodeModule* modp) {
    return s_defaults.count(modp->origName());
}

void V3VhdlLink::checkDefaults() {
    for (AstNodeModule* const modp : v3Global.rootp()->modulespList()) {
        if (modp->dead() || modp->parameterizedTemplate()) continue;
        modp->foreach([](const AstCell* cellp) {
            if (!cellp->modp()) return;
            const auto it = s_defaults.find(cellp->modp()->origName());
            if (it == s_defaults.end()) return;
            for (const AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
                if (pinp->exprp()) continue;
                const auto knownIt = it->second.find(pinp->modVarp()->name());
                if (knownIt == it->second.end() || knownIt->second) continue;
                pinp->v3warn(E_UNSUPPORTED, "Unsupported: default of VHDL port "
                                                << pinp->modVarp()->prettyNameQ()
                                                << ", which is no known value of its type"
                                                   " with these generics. Connect the port.");
            }
        });
    }
}

void V3VhdlLink::beforeParam() { checkTypes(true); }

void V3VhdlLink::afterParam() {
    checkTypes(false);
    checkDefaults();
}

V3VhdlLink::Boundary& V3VhdlLink::boundaryOf(AstCell* cellp) {
    if (!s_boundaries.count(cellp->fileline())) {
        cellp->fileline(new FileLine{cellp->fileline()});
    }
    return s_boundaries[cellp->fileline()];
}

void V3VhdlLink::findNames(AstCell* cellp, const VSymEnt* scopep) {
    const auto it = s_boundaries.find(cellp->fileline());
    if (it == s_boundaries.end()) return;
    NameFinder finder{cellp, it->second};
    finder.checkInstance();
    finder.find(scopep);
    finder.warn();
}

AstNodeModule* V3VhdlLink::newAbsent(FileLine* flp, const std::string& name,
                                     const std::string& libname, const std::string& why) {
    s_absent.emplace(name, why);
    AstNodeModule* const modp = new AstNotFoundModule{flp, name, libname};
    modp->inLibrary(true);  // It is no top
    return modp;
}

void V3VhdlLink::bindPin(AstPin* pinp, const AstVar* portp, const std::string& what) {
    pinp->fileline(new FileLine{pinp->fileline()});
    s_componentPorts.emplace(pinp->fileline(),
                             ComponentPort{portp->fileline(), what, portp->direction(),
                                           portp->width(), portp->isDouble()});
}

void V3VhdlLink::bindGenerics(AstCell* cellp, const std::vector<ComponentGeneric>& generics) {
    if (generics.empty()) return;
    cellp->fileline(new FileLine{cellp->fileline()});
    s_componentGenerics.emplace(cellp->fileline(), generics);
}

void V3VhdlLink::checkCell(const AstCell* cellp) {
    if (s_componentGenerics.empty()) return;
    const auto it = s_componentGenerics.find(cellp->fileline());
    if (it == s_componentGenerics.end()) return;
    for (const AstNode* nodep = cellp->modp()->stmtsp(); nodep; nodep = nodep->nextp()) {
        const AstVar* const varp = VN_CAST(nodep, Var);
        if (!varp || !varp->isParam()) continue;
        for (const ComponentGeneric& generic : it->second) {
            if (generic.name == varp->name()) checkGeneric(generic, varp);
        }
    }
}

bool V3VhdlLink::checkPin(const AstPin* pinp) {
    const auto it = s_componentPorts.find(pinp->fileline());
    if (it == s_componentPorts.end()) return true;
    const ComponentPort& port = it->second;
    const AstVar* const varp = pinp->modVarp();
    const AstNodeDType* const dtypep = varp->dtypep()->skipRefp();
    std::string problem;
    if (varp->direction() != port.direction) {
        problem = "is an "s + port.direction.prettyName() + ", but an "
                  + varp->direction().prettyName();
    } else if (port.isReal ? !dtypep->isDouble() : !dtypep->isIntegralOrPacked()) {
        problem = (port.isReal ? "is a real" : "has " + bits(port.width)) + ", but is of type "
                  + dtypep->prettyDTypeNameQ();
    } else if (dtypep->width() != port.width) {
        problem = "has " + bits(port.width) + ", but " + std::to_string(dtypep->width());
    }
    if (problem.empty()) return true;
    misfit(port.flp, port.what, problem, "port", varp);
    return false;
}

void V3VhdlLink::link(const std::set<AstNodeModule*>& vhdlModules) {
    for (AstNodeModule* const modp : v3Global.rootp()->modulespList()) {
        const auto it = s_defaults.find(modp->origName());
        if (it == s_defaults.end()) continue;
        modp->foreach([&](const AstVar* varp) {
            const auto knownIt = it->second.find(varp->name());
            if (knownIt != it->second.end() && !knownIt->second) {
                varp->valuep()->unlinkFrBack()->deleteTree();
            }
        });
    }
    // V3LinkCells has read all modules by now. Which generate branches remain is not known yet, so
    // V3Width reports these, together with the missing module.
    v3Global.rootp()->foreach([](AstCell* cellp) {
        if (!VN_IS(cellp->modp(), NotFoundModule)) return;
        const auto it = s_absent.find(cellp->modp()->origName());
        if (it == s_absent.end()) return;
        FileLine* const flp = cellp->modNameFileline();
        cellp->addHereThisAsNext(new AstElabDisplay{
            flp, VDisplayType::DT_ERROR, new AstConst{flp, AstConst::String{}, it->second}});
    });
    UDEBUGONLY({
        // Only the modules this frontend emitted are subject to its contract; a mixed design
        // also holds SystemVerilog modules, whose nodes the width pass has not seen yet
        for (AstNodeModule* const modp : vhdlModules) {
            std::set<const AstNode*> boundps;  // SystemVerilog too: what a bind has put here
            modp->foreach([&](const AstCell* cellp) {
                if (!cellp->fromBind()) return;
                cellp->foreach([&](const AstNode* np) { boundps.insert(np); });
            });
            modp->foreach([&](AstNode* np) {
                if (boundps.count(np)) return;
                UASSERT_OBJ(!np->getChildDTypep(), np, "childDTypep in committed VHDL AST");
                if (VN_IS(np, ParseRef) || VN_IS(np, Dot)) {
                    // An external name, which is linked later. As a whole it has its type.
                    UASSERT_OBJ(np->dtypep() || VN_IS(np->backp(), Dot), np,
                                "Name without dtype in committed VHDL AST");
                    return;
                }
                if (AstNodeExpr* const ep = VN_CAST(np, NodeExpr)) {
                    UASSERT_OBJ(ep->dtypep(), np,
                                "Expression without dtype in committed VHDL AST");
                }
                if (AstVar* const vp = VN_CAST(np, Var)) {
                    UASSERT_OBJ(vp->dtypep(), np, "Variable without dtype in committed VHDL AST");
                }
            });
        }
    });
}
