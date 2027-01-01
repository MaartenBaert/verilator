// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Default values of input ports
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

#include "V3PortDefault.h"

#include "V3Const.h"
#include "V3EmitV.h"

#include <map>
#include <set>
#include <sstream>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace {

//! The defaults of the inputs of a library as Verilog, by the name of the port
std::map<std::string, std::string> s_ofLibrary;

//! Nothing instantiates the module, so the default is what the input has until the user of the
//! model sets it
void makeInitial(AstVar* varp) {
    varp->noCReset(true);
    varp->icoMaybeWritten(true);
    FileLine* const flp = new FileLine{varp->valuep()->fileline()};
    flp->warnOff(V3ErrorCode::PROCASSWIRE, true);
    flp->warnOff(V3ErrorCode::E_CONSTWRITTEN, true);
    AstAssign* const assp = new AstAssign{flp, new AstVarRef{flp, varp, VAccess::WRITE},
                                          VN_AS(varp->valuep()->unlinkFrBack(), NodeExpr)};
    varp->addNextHere(varp->lifetime().isAutomatic()
                          ? static_cast<AstNode*>(new AstInitialAutomatic{flp, assp})
                          : static_cast<AstNode*>(new AstInitialStatic{flp, assp}));
}

}  // namespace

void V3PortDefault::connectAll(AstNetlist* rootp) {
    std::vector<AstVar*> varps;  // The inputs with a default
    std::map<const AstVar*, const AstNodeModule*> modps;  // The module of each
    for (AstNodeModule* modp = rootp->modulesp(); modp; modp = VN_AS(modp->nextp(), NodeModule)) {
        for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            AstVar* const varp = VN_CAST(nodep, Var);
            if (!varp || !varp->isInput() || !varp->valuep()) continue;
            varps.push_back(varp);
            modps.emplace(varp, modp);
        }
    }
    if (varps.empty()) return;
    std::set<const AstNodeModule*> instancedps;  // Modules that have an instance
    std::map<const AstVar*, std::vector<AstPin*>> openps;  // The pins that take the default
    rootp->foreach([&](AstCell* cellp) {
        instancedps.insert(cellp->modp());
        for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            if (!pinp->exprp() && modps.count(pinp->modVarp())) {
                openps[pinp->modVarp()].push_back(pinp);
            }
        }
    });
    for (AstVar* const varp : varps) {
        const bool isTop = !instancedps.count(modps.at(varp));
        const bool isLibrary = isTop && !v3Global.opt.libCreate().empty();
        if (isTop && !isLibrary) {
            makeInitial(varp);
            continue;
        }
        if (isLibrary || openps.count(varp)) {
            // What it names, such as a parameter, is in the module of the port
            V3Const::constifyParamsEdit(varp);
            if (isLibrary) {
                // The module that stands for the library has the instances, and gives the library
                // the values of all inputs
                std::ostringstream text;
                V3EmitV::verilogForTree(varp->valuep(), text);
                s_ofLibrary[varp->name()] = text.str();
            }
            for (AstPin* const pinp : openps[varp]) {
                UINFO(5, "Default for " << pinp);
                pinp->exprp(VN_AS(varp->valuep(), NodeExpr)->cloneTree(false));
            }
        }
        varp->valuep()->unlinkFrBack()->deleteTree();
    }
}

AstNode* V3PortDefault::withDefault(AstVar* portp, const std::string& name) {
    const auto it = s_ofLibrary.find(name);
    if (it == s_ofLibrary.end()) return portp;
    AstTextBlock* const blockp = new AstTextBlock{portp->fileline(), "", " = ", ""};
    blockp->add(portp);
    blockp->add(it->second);
    return blockp;
}
