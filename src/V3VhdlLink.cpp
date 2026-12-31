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

#include <map>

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

//! What to report for each entity without a module, by name
std::map<std::string, std::string> s_absent;
//! The other modules of each entity, by its name
std::multimap<std::string, const AstNodeModule*> s_versions;

//! Report what a bind in a file that V3LinkCells has read put only into the module with the name
//! of the entity. The frontend has done the others for all modules.
void checkBinds(const AstNodeModule* modp) {
    const auto range = s_versions.equal_range(modp->origName());
    if (range.first == range.second) return;
    modp->foreach([&](const AstCell* cellp) {
        if (!cellp->fromBind()) return;
        for (auto it = range.first; it != range.second; ++it) {
            if (it->second->exists([&](const AstCell* otherp) {  //
                    return otherp->fromBind() && otherp->name() == cellp->name();
                })) {
                continue;
            }
            cellp->v3warn(E_UNSUPPORTED,
                          "Unsupported: bind to VHDL entity '"
                              << modp->origName()
                              << "' in a file from a library directory, as the entity has"
                                 " several modules. Name the file on the command line.");
            return;
        }
    });
}

}  // namespace

AstNodeModule* V3VhdlLink::newAbsent(FileLine* flp, const std::string& name,
                                     const std::string& libname, const std::string& why) {
    s_absent.emplace(name, why);
    AstNodeModule* const modp = new AstNotFoundModule{flp, name, libname};
    modp->inLibrary(true);  // It is no top
    return modp;
}

void V3VhdlLink::addVersion(const std::string& entity, AstNodeModule* modp) {
    s_versions.emplace(entity, modp);
}

void V3VhdlLink::bindPin(AstPin* pinp, FileLine* portFlp, const std::string& what,
                         const VDirection& direction, int width) {
    pinp->fileline(new FileLine{pinp->fileline()});
    s_componentPorts.emplace(pinp->fileline(), ComponentPort{portFlp, what, direction, width});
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
        problem = "has " + std::to_string(port.width) + (port.width == 1 ? " bit" : " bits")
                  + ", but " + std::to_string(dtypep->width());
    }
    if (problem.empty()) return true;
    port.flp->v3error("VHDL: " << port.what << ' ' << problem << " in the Verilog module\n"
                               << port.flp->warnContextPrimary() << '\n'
                               << varp->warnOther() << "... Location of port "
                               << varp->prettyNameQ() << " of the module\n"
                               << varp->warnContextSecondary());
    return false;
}

void V3VhdlLink::link(const std::set<AstNodeModule*>& vhdlModules) {
    for (const AstNodeModule* modp = v3Global.rootp()->modulesp(); modp;
         modp = VN_AS(modp->nextp(), NodeModule)) {
        checkBinds(modp);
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
