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
#include "V3VhdlLink.h"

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
    AstNodeModule* m_modp;  // The module of the input
    AstNodeProcedure* m_initp;  // What assigns it at the start
    AstAssign* m_assignp;  // The assignment in that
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

//! Whether it is a number: a constant of a packed type, or a real
bool isNumber(const AstNodeExpr* valuep) {
    const AstConst* const constp = VN_CAST(valuep, Const);
    return constp && !constp->num().isNull() && !constp->num().isString()
           && (constp->isDouble() || constp->dtypep()->skipRefp()->isIntegralOrPacked());
}

//! Give the pin the value of the port. A number can be there as if it was written there. What
//! V3Width makes of others, such as null, depends on where they are, so they stay in an assignment
//! at the start, but to a variable next to the instance.
void connect(AstCell* cellp, AstPin* pinp, AstAssign* assignp) {
    if (isNumber(assignp->rhsp())) {
        pinp->exprp(assignp->rhsp()->cloneTree(false));
        return;
    }
    const AstVar* const portp = pinp->modVarp();
    AstVar* const varp
        = new AstVar{portp->fileline(), VVarType::MODULETEMP,
                     "__Vdefault_" + cellp->name() + "__" + portp->name(), portp->dtypep()};
    varp->noCReset(true);
    AstAssign* const newp = assignp->cloneTree(false);
    VN_AS(newp->lhsp(), VarRef)->varp(varp);
    cellp->addNextHere(new AstInitialStatic{assignp->fileline(), newp});
    cellp->addNextHere(varp);
    pinp->exprp(new AstVarRef{pinp->fileline(), varp, VAccess::READ});
}

//! The value as Verilog, or nothing if it is not one that all tools read
std::string verilogOf(const AstNodeExpr* valuep) {
    if (!isNumber(valuep)) return "";
    const V3Number& value = VN_AS(valuep, Const)->num();
    if (value.isDouble()) {
        if (!std::isfinite(value.toDouble())) return "";
        std::ostringstream text;
        text << std::scientific << std::setprecision(17) << value.toDouble();
        return text.str();
    }
    V3Number num{valuep->fileline(), valuep->width(), 0};  // With a size
    num.opAssign(value);
    return num.ascii(true, true);
}

}  // namespace

void V3PortDefault::connectAll(AstNetlist* rootp) {
    const std::vector<Default> defaults = findDefaults(rootp);
    if (defaults.empty()) return;
    std::set<const AstNodeModule*> instancedps;  // Modules that have an instance
    // By input, the pins that are open, and their cells
    std::map<const AstVar*, std::vector<std::pair<AstCell*, AstPin*>>> openps;
    for (const Default& def : defaults) openps[def.varp()];
    rootp->foreach([&](AstCell* cellp) {
        instancedps.insert(cellp->modp());
        for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            const auto it = openps.find(pinp->modVarp());
            if (!pinp->exprp() && it != openps.end()) it->second.emplace_back(cellp, pinp);
        }
    });
    for (const Default& def : defaults) {
        AstVar* const varp = def.varp();
        const bool isTop = !instancedps.count(def.m_modp);
        const bool isLibrary = isTop && !v3Global.opt.libCreate().empty();
        // Nothing instantiates a top, so the default stays its initial value, which also replaces
        // what C++ sets before the first eval(). In VHDL it has none there.
        if (isTop && !isLibrary && !V3VhdlLink::hasDefaults(def.m_modp)) continue;
        const auto& pairs = openps.at(varp);
        if (isLibrary || !pairs.empty()) {
            // What it names, such as a parameter, is in the module of the port
            V3Const::constifyParamsEdit(def.m_assignp->rhsp());
            if (isLibrary) {
                // The module that stands for the library has the instances, and gives the library
                // the values of all inputs
                const std::string text = verilogOf(def.m_assignp->rhsp());
                if (text.empty()) {
                    varp->v3warn(PINMISSING,
                                 "Default of "
                                     << varp->prettyNameQ()
                                     << " is lost, as the wrapper of a library or hierarchical"
                                        " block cannot have such a value\n"
                                     << varp->warnMore()
                                     << "... Instances that leave it open have 0 instead."
                                        " Connect it in all of them, then turn this off here");
                } else {
                    s_ofLibrary.emplace(varp->pinNum(), text);
                }
            }
            for (const auto& pair : pairs) {
                UINFO(5, "Default for " << pair.second);
                connect(pair.first, pair.second, def.m_assignp);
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
