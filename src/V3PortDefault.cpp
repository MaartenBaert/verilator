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

#include <cmath>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace {

//! The defaults of the inputs of a library as Verilog, by the number of the port, as later passes
//! rename ports
std::map<int, std::string> s_ofLibrary;

//! An input with a default, as V3LinkParse leaves it
struct Default final {
    AstNodeModule* m_modp;
    AstNodeProcedure* m_initp;  // What assigns it at the start
    AstAssign* m_assignp;
    AstVar* varp() const { return VN_AS(m_assignp->lhsp(), VarRef)->varp(); }
};

//! A module does not write its own inputs, so there is no other assignment like these
std::vector<Default> findDefaults(AstNetlist* rootp) {
    std::vector<Default> result;
    for (AstNodeModule* const modp : rootp->modulespList()) {
        for (AstNode* const nodep : modp->stmtspList()) {
            if (!VN_IS(nodep, InitialStatic) && !VN_IS(nodep, InitialAutomatic)) continue;
            AstNodeProcedure* const initp = VN_AS(nodep, NodeProcedure);
            AstAssign* const assignp = VN_CAST(initp->stmtsp(), Assign);
            const AstVarRef* const refp = assignp ? VN_CAST(assignp->lhsp(), VarRef) : nullptr;
            if (refp && refp->varp()->isInput()) result.push_back({modp, initp, assignp});
        }
    }
    return result;
}

//! The value as Verilog, or nothing if it is not one that all tools read: only of a packed type,
//! or a finite real
std::string verilogOf(const AstNodeExpr* valuep) {
    const AstConst* const constp = VN_CAST(valuep, Const);
    if (!constp || constp->num().isString()) return "";
    if (constp->num().isDouble()) {
        const double value = constp->num().toDouble();
        if (!std::isfinite(value)) return "";
        std::ostringstream text;
        text << std::scientific << std::setprecision(17) << value;
        return text.str();
    }
    return valuep->dtypep()->skipRefp()->isIntegralOrPacked() ? constp->num().ascii() : "";
}

}  // namespace

void V3PortDefault::connectAll(AstNetlist* rootp) {
    const std::vector<Default> defaults = findDefaults(rootp);
    if (defaults.empty()) return;
    std::set<const AstNodeModule*> instancedps;  // Modules that have an instance
    std::map<const AstVar*, std::vector<AstPin*>> openps;  // By input, the pins that are open
    for (const Default& def : defaults) openps[def.varp()];
    rootp->foreach([&](AstCell* cellp) {
        instancedps.insert(cellp->modp());
        for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            const auto it = openps.find(pinp->modVarp());
            if (!pinp->exprp() && it != openps.end()) it->second.push_back(pinp);
        }
    });
    for (const Default& def : defaults) {
        AstVar* const varp = def.varp();
        const bool isTop = !instancedps.count(def.m_modp);
        const bool isLibrary = isTop && !v3Global.opt.libCreate().empty();
        // Nothing instantiates a top, so the default is what the input has until the user of the
        // model sets it. In VHDL it has none there.
        if (isTop && !isLibrary
            && v3Global.opt.fileSourceLang(varp->fileline()->filename()) != V3SourceLang::VHDL) {
            continue;
        }
        const std::vector<AstPin*>& pinps = openps.at(varp);
        if (isLibrary || !pinps.empty()) {
            // What it names, such as a parameter, is in the module of the port
            V3Const::constifyParamsEdit(def.m_assignp->rhsp());
            AstNodeExpr* const valuep = def.m_assignp->rhsp();
            if (isLibrary) {
                // The module that stands for the library has the instances, and gives the library
                // the values of all inputs
                const std::string text = verilogOf(valuep);
                if (text.empty()) {
                    varp->v3info("The library has no default for "
                                 << varp->prettyNameQ()
                                 << ", as its wrapper cannot have that value."
                                    " Connect it in all instances.");
                } else {
                    s_ofLibrary.emplace(varp->pinNum(), text);
                }
            }
            for (AstPin* const pinp : pinps) {
                UINFO(5, "Default for " << pinp);
                pinp->exprp(valuep->cloneTree(false));
            }
        }
        varp->noCReset(false);
        def.m_initp->unlinkFrBack()->deleteTree();
    }
}

AstNode* V3PortDefault::withDefault(AstVar* portp) {
    const auto it = s_ofLibrary.find(portp->pinNum());
    if (it == s_ofLibrary.end()) return portp;
    AstTextBlock* const blockp = new AstTextBlock{portp->fileline(), "", " = ", ""};
    blockp->add(portp);
    blockp->add(it->second);
    return blockp;
}
