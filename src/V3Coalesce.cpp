// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Coalesce variables connected by single assignments
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2003-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
// V3Coalesce's Transformations:
//
// A continuous assignment of one whole variable to another, 'assign a = b', makes
// 'a' nothing but a copy of 'b'. Redirect every reference to 'a' at 'b', so the
// two are a single signal as far as the rest of the compiler is concerned. This is
// done transitively, so a chain of copies collapses onto the signal at the end of
// it in one pass.
//
// Inside a procedure that writes 'b' with a blocking assignment, 'a' is not a copy of 'b'
// but has the value from before the procedure, so its references there are kept.
//
// The assignment itself is kept, so 'a' still holds the value, and remains
// traceable and visible via the VPI.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Coalesce.h"

#include "V3Stats.h"

#include <set>
#include <utility>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################

class CoalesceVisitor final : public VNVisitorConst {
    // NODE STATE
    // Cleared on netlist
    //  AstVarScope::user1p()  -> AstVarScope*. The signal this one is a copy of
    //  AstVarScope::user2()   -> uint64_t. Number of references that write it
    //  AstVarScope::user3()   -> int. Where blocking assignments write it, WRITTEN_*
    const VNUser1InUse m_user1InUse;
    const VNUser2InUse m_user2InUse;
    const VNUser3InUse m_user3InUse;
    static constexpr int WRITTEN_PROC = 1;  // In a procedure
    static constexpr int WRITTEN_FTASK = 2;  // In a function or task, called from anywhere

    // STATE
    const AstNode* m_bodyp = nullptr;  // Procedure, function or task being visited
    bool m_delayed = false;  // In the target of a non-blocking assignment
    // All references with the body they are in, to redirect at the end
    std::vector<std::pair<AstNodeVarRef*, const AstNode*>> m_refps;
    // Variables that blocking assignments write in each procedure
    std::set<std::pair<const AstNode*, const AstVarScope*>> m_written;
    VDouble0 m_nCoalesced;  // Number of coalesced variables, for statistics
    VDouble0 m_nReplaced;  // Number of redirected references, for statistics

    // METHODS
    // Whether the given variable can be replaced by whatever is driving it
    static bool isCoalescible(const AstVarScope* vscp) {
        const AstVar* const varp = vscp->varp();
        if (varp->dtypep()->skipRefp()->isCompound()) return false;
        if (varp->delayp()) return false;
        if (varp->isForced()) return false;
        if (varp->isSigUserRWPublic()) return false;
        // An inout is also driven from outside, so its internal driver is not its value
        if (varp->direction().isInout()) return false;
        // The user asked for it to be split, which needs the variable itself
        if (varp->attrSplitVar()) return false;
        if (varp->isSc()) return false;
        if (const AstIface* const ifacep = VN_CAST(vscp->scopep()->modp(), Iface)) {
            if (ifacep->hasVirtualRef()) return false;
        }
        return true;
    }

    static void noteCopy(const AstNodeAssign* nodep) {
        // Don't do it if there is a timing control
        if (nodep->timingControlp()) return;
        // Must be a whole variable assigned from a whole variable
        const AstVarRef* const lhsp = VN_CAST(nodep->lhsp(), VarRef);
        if (!lhsp) return;
        const AstVarRef* const rhsp = VN_CAST(nodep->rhsp(), VarRef);
        if (!rhsp) return;
        // Check types: plain vectors of the same width, or the same type. A copy that
        // reshapes a packed struct or array is kept, as V3Decompose splits along its shape.
        const AstNodeDType* const lDtp = lhsp->dtypep()->skipRefp();
        const AstNodeDType* const rDtp = rhsp->dtypep()->skipRefp();
        if (VN_IS(lDtp, BasicDType) && VN_IS(rDtp, BasicDType)) {
            UASSERT_OBJ(lDtp->width() == rDtp->width(), nodep, "Malformed assignment");
        } else if (!lDtp->sameTree(rDtp)) {
            return;
        }
        // Both sides must be compatible
        AstVarScope* const lVscp = lhsp->varScopep();
        if (!isCoalescible(lVscp)) return;
        AstVarScope* const rVscp = rhsp->varScopep();
        if (!isCoalescible(rVscp)) return;
        // Note the replacement
        lVscp->user1p(rVscp);
    }

    // The signal the given one is a copy of, or nullptr if it is not a copy of one
    static AstVarScope* driverOf(AstVarScope* vscp) {
        // Don't substitute if written more than once
        if (vscp->user2() != 1) return nullptr;
        return VN_AS(vscp->user1p(), VarScope);
    }

    // The signal the given one is ultimately a copy of, or nullptr if no such signal.
    // This compresses the chain of copies as it goes so amortized cost to O(1) in practice.
    static AstVarScope* findEquivalent(AstVarScope* vscp) {
        // Walk to the end of the chain, pointing each variable at its grandparent on the
        // way, so the chain halves in length on every walk of it. A cycle halves the
        // same way until it is a variable pointing at itself, which is how it's found.
        for (AstVarScope *midp = driverOf(vscp), *nextp; midp; vscp = midp, midp = nextp) {
            // Don't do it if circular (or driven from a cycle)
            if (midp == vscp) return nullptr;
            nextp = driverOf(midp);
            if (!nextp) return midp;  // 'midp' is the end of the chain
            vscp->user1p(nextp);
        }
        // 'vscp' is not a copy of anything
        return nullptr;
    }

    // Whether code in the given body may run after a blocking write of the signal in the same
    // run of a procedure, which a copy of the signal does not show yet
    bool mayFollowWrite(const AstNode* bodyp, const AstVarScope* vscp) const {
        if (!bodyp) return false;
        if (vscp->user3() & WRITTEN_FTASK) return true;
        if (VN_IS(bodyp, NodeFTask)) return vscp->user3();
        return m_written.count({bodyp, vscp});
    }

    // VISITORS
    void visit(AstNodeVarRef* nodep) override {
        m_refps.emplace_back(nodep, m_bodyp);
        if (!nodep->access().isWriteOrRW()) return;
        AstVarScope* const vscp = nodep->varScopep();
        vscp->user2Inc();
        if (!m_bodyp || m_delayed) return;
        const bool ftask = VN_IS(m_bodyp, NodeFTask);
        vscp->user3(vscp->user3() | (ftask ? WRITTEN_FTASK : WRITTEN_PROC));
        if (!ftask) m_written.emplace(m_bodyp, vscp);
    }
    void visit(AstAssignDly* nodep) override {
        iterateAndNextConstNull(nodep->rhsp());
        if (nodep->timingControlp()) iterateConst(nodep->timingControlp());
        VL_RESTORER(m_delayed);
        m_delayed = true;
        iterateAndNextConstNull(nodep->lhsp());
    }
    void visit(AstNodeProcedure* nodep) override {
        VL_RESTORER(m_bodyp);
        m_bodyp = nodep;
        iterateChildrenConst(nodep);
    }
    void visit(AstNodeFTask* nodep) override {
        VL_RESTORER(m_bodyp);
        m_bodyp = nodep;
        iterateChildrenConst(nodep);
    }
    void visit(AstAssignW* nodep) override {
        iterateChildrenConst(nodep);
        // continuous assignment
        noteCopy(nodep);
    }
    void visit(AstAlways* nodep) override {
        visit(static_cast<AstNodeProcedure*>(nodep));
        // always_comb with single assignment
        if (nodep->keyword() != VAlwaysKwd::ALWAYS_COMB) return;
        const AstAssign* const assignp = VN_CAST(nodep->stmtsp(), Assign);
        if (!assignp || assignp->nextp()) return;
        noteCopy(assignp);
    }
    void visit(AstNode* nodep) override { iterateChildrenConst(nodep); }

    // CONSTRUCTORS
    explicit CoalesceVisitor(AstNetlist* nodep) {
        // Gather the references and the copy assignments
        iterateConst(nodep);

        // Redirect the references at the signal each chain of copies ends on
        for (const auto& pair : m_refps) {
            AstNodeVarRef* const refp = pair.first;
            AstVarScope* const vscp = refp->varScopep();
            AstVarScope* const rootp = findEquivalent(vscp);
            if (!rootp) continue;
            // The sole write of a copy is the copy assignment itself, keep it
            if (refp->access().isWriteOrRW()) {
                ++m_nCoalesced;
                continue;
            }
            if (mayFollowWrite(pair.second, rootp)) continue;
            // Redirect reference
            rootp->varp()->propagateAttrFrom(vscp->varp());
            refp->varp(rootp->varp());
            refp->varScopep(rootp);
            ++m_nReplaced;
        }

        V3Stats::addStat("Optimizations, Coalesced references", m_nReplaced);
        V3Stats::addStat("Optimizations, Coalesced variables", m_nCoalesced);
    }
    ~CoalesceVisitor() override = default;

public:
    static void apply(AstNetlist* nodep) { CoalesceVisitor{nodep}; }
};

//######################################################################
// V3Coalesce class functions

void V3Coalesce::coalesceAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    CoalesceVisitor::apply(nodep);
    V3Global::dumpCheckGlobalTree("coalesce", 0, dumpTreeEitherLevel() >= 3);
}
