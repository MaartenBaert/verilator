// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Scheduling of asynchronous resets at the start
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
// V3SchedStart's Transformations:
//
// V3FirstChange makes a process of what a register does while its asynchronous reset is active. It
// is logic: it follows the reset, and what the registers are reset to. Add it to the combinational
// logic of the 'settle' region, and only there, as later the edges of the reset run the register.
// So the first value of a register is there before the 'act' region first looks at the triggers,
// also if the reset comes from logic, or from another register that is reset.
//
// Unlike logic in Verilog, these processes might form a loop, for example if a register makes the
// reset of others that includes its own. A loop is cut where it leaves the register: what reads it
// becomes hybrid logic, which runs again if the register changes. Then the resets are computed
// from the values of the declarations before a register follows them. In a loop a process only
// runs again for its reset, not for the value that it loads. So one that counts, instead of
// loading a constant like a reset, does that once.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Graph.h"
#include "V3Sched.h"
#include "V3SenTree.h"
#include "V3Stats.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace V3Sched {

namespace {

using VarScopes = std::unordered_set<const AstVarScope*>;

VarScopes writtenVars(const Process& process) {
    VarScopes resultps;
    process.m_procp->foreach([&](const AstVarRef* refp) {
        if (refp->access().isWriteOrRW()) resultps.insert(refp->varScopep());
    });
    return resultps;
}

// The variables that are in a loop
VarScopes findLoops(const std::vector<const ProcessList*>& procLists) {
    V3Graph graph;
    std::unordered_map<const AstVarScope*, V3GraphVertex*> vtxps;
    const auto varVtxp = [&](const AstVarScope* vscp) {
        V3GraphVertex*& vtxpr = vtxps[vscp];
        if (!vtxpr) vtxpr = new V3GraphVertex{&graph};
        return vtxpr;
    };
    for (const ProcessList* const procListp : procLists) {
        for (const Process& process : *procListp) {
            V3GraphVertex* const procVtxp = new V3GraphVertex{&graph};
            for (const AstVarScope* const vscp : process.m_implicitSen) {
                new V3GraphEdge{&graph, varVtxp(vscp), procVtxp, 1};
            }
            for (const AstVarScope* const vscp : writtenVars(process)) {
                new V3GraphEdge{&graph, procVtxp, varVtxp(vscp), 1};
            }
        }
    }
    graph.stronglyConnected(&V3GraphEdge::followAlwaysTrue);
    VarScopes resultps;
    for (const auto& pair : vtxps) {
        if (pair.second->color()) resultps.insert(pair.first);
    }
    return resultps;
}

}  // namespace

void addStart(AstNetlist* netlistp, ProcessList& comb, ProcessList& hybrid, ProcessList& start) {
    if (start.empty()) return;
    for (Process& process : start) {
        process.m_implicitSen = util::computeImplicitSensitivities(process.m_procp);
    }
    const VarScopes loopps = findLoops({&comb, &hybrid, &start});
    VarScopes cutps;  // The registers in a loop
    for (Process& process : start) {
        for (const AstVarScope* const vscp : writtenVars(process)) {
            if (loopps.count(vscp)) cutps.insert(vscp);
        }
        VarScopes resetps;
        if (const AstIf* const ifp = VN_CAST(process.m_procp->stmtsp(), If)) {
            ifp->condp()->foreach(
                [&](const AstVarRef* refp) { resetps.insert(refp->varScopep()); });
        }
        for (const AstVarScope* const vscp : VarScopes{process.m_implicitSen}) {
            if (loopps.count(vscp) && !resetps.count(vscp)) process.m_implicitSen.erase(vscp);
        }
        // V3Order drops logic that nothing changes, but this must run once
        if (process.m_implicitSen.empty()) {
            AstNodeProcedure* const procp = process.m_procp;
            FileLine* const flp = procp->fileline();
            AstVarScope* const firstp = netlistp->stlFirstIterationp();
            procp->addStmtsp(new AstIf{flp, new AstVarRef{flp, firstp, VAccess::READ},
                                       procp->stmtsp()->unlinkFrBackWithNext()});
            process.m_implicitSen.insert(firstp);
        }
    }
    V3Stats::addStat("Scheduling, Start, registers cut from a loop", cutps.size());

    SenTreeFinder finder{netlistp};
    AstSenTree* const combp = finder.getComb();
    ProcessList newComb;
    ProcessList newHybrid;
    const auto add = [&](Process& process) {
        FileLine* const flp = process.m_procp->fileline();
        AstSenItem* itemsp = nullptr;
        process.m_procp->foreach([&](const AstVarRef* refp) {
            AstVarScope* const vscp = refp->varScopep();
            if (!cutps.count(vscp) || !process.m_implicitSen.erase(vscp)) return;
            itemsp = AstNode::addNext(itemsp,
                                      new AstSenItem{flp, VEdgeType::ET_HYBRID,
                                                     new AstVarRef{flp, vscp, VAccess::READ}});
        });
        if (itemsp) {
            AstSenTree* const senTreep = new AstSenTree{flp, itemsp};
            if (process.m_senTreep->hasHybrid()) {
                senTreep->addSensesp(process.m_senTreep->sensesp()->cloneTree(true));
            }
            process.m_senTreep = finder.getSenTree(senTreep);
            VL_DO_DANGLING(senTreep->deleteTree(), senTreep);
        }
        (process.m_senTreep->hasHybrid() ? newHybrid : newComb).add(std::move(process));
    };
    for (Process& process : start) process.m_senTreep = combp;
    for (ProcessList* const procListp : {&comb, &hybrid, &start}) {
        for (Process& process : *procListp) add(process);
    }
    comb = std::move(newComb);
    hybrid = std::move(newHybrid);
    start = ProcessList{};
}

}  // namespace V3Sched
