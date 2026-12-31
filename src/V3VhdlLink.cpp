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
//! By the location of the instance, which is one of its own and stays when a module is cloned
std::map<const FileLine*, V3VhdlLink::Boundary> s_boundaries;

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
class NameFinder final {
    // TYPES
    //! A name to find
    struct Wanted final {
        AstParseRef* refp;
        std::string text;  // As written, or as the port that `.*` connects is declared
        bool anyCase;  // It is a name of VHDL, and no extended identifier
        std::map<std::string, const AstNode*> foundps;  // By the name in the symbol table
    };

    // STATE
    AstCell* const m_cellp;  // The instance
    V3VhdlLink::Boundary m_boundary;  // What that has to do with VHDL
    std::multimap<std::string, Wanted> m_wanted;  // By the text in lower case

    // METHODS
    static bool isExtended(const std::string& name) {
        return AstNode::prettyName(name)[0] == '\\';
    }
    //! A name as the declaration writes it, but without the backslashes of VHDL
    static std::string declaredText(const AstNode* nodep, const std::string& name, bool vhdl) {
        const std::string pretty = AstNode::prettyName(name);
        if (!vhdl) return pretty;
        const auto it = s_spellings.find(spellingKey(nodep->fileline(), pretty));
        return V3VhdlLink::literal(it == s_spellings.end() ? pretty : it->second);
    }
    void want(AstParseRef* refp, const std::string& text, bool anyCase) {
        m_wanted.emplace(VString::downcase(text), Wanted{refp, text, anyCase, {}});
    }
    void wantAll() {
        std::set<const AstParseRef*> doneps;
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
                want(refp, declaredText(it->second, it->first, true), !isExtended(it->first));
                doneps.insert(refp);
            }
        }
        if (!m_boundary.bound.flp) return;
        m_cellp->foreach([&](AstParseRef* refp) {
            const AstDot* const dotp = VN_CAST(refp->backp(), Dot);
            if ((dotp && dotp->rhsp() == refp) || doneps.count(refp)) return;
            want(refp, refp->prettyName(), false);
        });
    }
    //! Compare something in the symbol table of a scope with all names
    void consider(const std::string& name, const AstNode* nodep, bool vhdl) {
        if (!VN_IS(nodep, Var) && !VN_IS(nodep, EnumItem)) return;
        const bool anyCase = vhdl && !isExtended(name);
        const std::string pretty = AstNode::prettyName(name);
        const std::string text = vhdl ? V3VhdlLink::literal(pretty) : pretty;
        const auto range = m_wanted.equal_range(VString::downcase(text));
        for (auto it = range.first; it != range.second; ++it) {
            Wanted& wanted = it->second;
            if (anyCase || wanted.anyCase || text == wanted.text) {
                wanted.foundps.emplace(name, nodep);
            }
        }
    }
    void ambiguous(const Wanted& wanted, bool vhdl) const {
        std::string list;
        std::size_t left = wanted.foundps.size();
        for (const auto& found : wanted.foundps) {
            const std::string text = declaredText(found.second, found.first, vhdl);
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
    //! Use what a scope has for the names, and forget these
    void take(bool vhdl) {
        for (auto it = m_wanted.begin(); it != m_wanted.end();) {
            const Wanted& wanted = it->second;
            if (wanted.foundps.empty()) {
                ++it;
                continue;
            }
            const auto& found = *wanted.foundps.begin();
            const std::string declared = declaredText(found.second, found.first, vhdl);
            if (wanted.foundps.size() > 1) {
                ambiguous(wanted, vhdl);
            } else if (vhdl) {
                m_boundary.bound.spellings.add(wanted.text, declared);
            } else {  // VHDL declares the port that this name in Verilog is for
                m_boundary.instance.spellings.add(declared, wanted.text);
            }
            wanted.refp->name(found.first);
            it = m_wanted.erase(it);
        }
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
    //! Look in the scopes as V3LinkDot does, from the innermost one on
    void find(const VSymEnt* scopep) {
        bool vhdl = m_boundary.bound.flp;  // Only the module that has the instance can be
        for (; scopep && !m_wanted.empty(); scopep = scopep->fallbackp()) {
            for (const auto& entry : *scopep) {
                if (entry.second->wildImported()) continue;  // Depends on earlier lookups
                consider(entry.first, entry.second->nodep(), vhdl);
            }
            take(vhdl);
            for (const VSymEnt* const packagep : scopep->wildImportps()) {
                for (const auto& entry : *packagep) {
                    if (!entry.second->exported()) continue;
                    consider(entry.first, entry.second->nodep(), false);
                }
            }
            take(false);
            vhdl = false;
        }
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

void V3VhdlLink::Spellings::warn(FileLine* flp, const std::string& what,
                                 const std::string& where) const {
    if (m_list.empty()) return;
    flp->v3warn(VHDLCASE, what << " does not write all names as " << where << " does: " << m_list
                               << ". Other tools may not find these.");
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

void V3VhdlLink::bindPin(AstPin* pinp, FileLine* portFlp, const std::string& what,
                         const VDirection& direction, int width) {
    pinp->fileline(new FileLine{pinp->fileline()});
    s_componentPorts.emplace(pinp->fileline(), ComponentPort{portFlp, what, direction, width});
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
    } else if (!dtypep->isIntegralOrPacked()) {
        problem = "is a vector, but of type " + dtypep->prettyDTypeNameQ();
    } else if (dtypep->width() != port.width) {
        problem = "has " + bits(port.width) + ", but " + std::to_string(dtypep->width());
    }
    if (problem.empty()) return true;
    misfit(port.flp, port.what, problem, "port", varp);
    return false;
}

void V3VhdlLink::link(const std::set<AstNodeModule*>& vhdlModules) {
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
