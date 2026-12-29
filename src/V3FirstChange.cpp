// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: First value of a signal as a change of it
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
// V3FirstChange's Transformations:
//
// With four states, a signal without an initial value is X until something writes it, and that
// runs each 'always @(list)' that has it, also if the value is 0. With two states that is no
// change. We take it that this happens at the start: a block with a list runs there once, unless
// every signal in the list has a value there: from its declaration, because it has two states, or
// because it comes from logic without a clock that reads only such signals, and at least one. What
// an assign with a delay or a clocking block writes gets its value later. For that only a change
// counts.
//
// This is for lists of levels only. A block with an edge or an 'iff' in its list is a register or
// a latch, also if there are levels in it, and nothing but its events may load it.
//
// It is also only for blocks that are written with a list. The blocks that Verilator makes for the
// clocking event of an assertion and the like, or for a VHDL process, are left alone.
//
// This runs just after V3Active, which has made combinational logic of the lists for which that
// is equivalent, so only the others still have a list.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3FirstChange.h"

#include "V3Stats.h"

#include <unordered_map>
#include <unordered_set>

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################

class FirstChangeVisitor final : public VNVisitor {
    // STATE
    // By variable, the statements that write it, or nullptr for any but logic without a clock
    std::unordered_map<const AstVarScope*, std::vector<const AstNode*>> m_writers;
    // By statement of logic without a clock, what it reads
    std::unordered_map<const AstNode*, std::vector<const AstVarScope*>> m_reads;
    // Variables with a value from the declaration, or that get their first value later, from an
    // assign with a delay or a clocking block
    std::unordered_set<const AstVarScope*> m_valueps;
    const AstNode* m_stmtp = nullptr;  // Current outermost statement of logic without a clock
    bool m_delayed = false;  // In an assign with a delay
    bool m_comb = false;  // In logic without a clock
    bool m_static = false;  // In the values of declarations
    VDouble0 m_statStart;  // Number of lists that run at the start

    // METHODS
    // Whether the type has four states in the source
    static bool isFourstate(const AstNodeDType* dtypep) {
        dtypep = dtypep->skipRefp();
        if (const AstNodeArrayDType* const arrayp = VN_CAST(dtypep, NodeArrayDType)) {
            return isFourstate(arrayp->subDTypep());
        }
        const AstNodeUOrStructDType* const structp = VN_CAST(dtypep, NodeUOrStructDType);
        if (!structp || structp->packed()) return dtypep->mimicsFourstate();
        for (const AstMemberDType* const memberp : structp->memberspList()) {
            if (isFourstate(memberp->subDTypep())) return true;
        }
        return false;
    }

    // Whether the variable has a value before anything runs
    bool hasValue(const AstVarScope* vscp) const {
        if (!isFourstate(vscp->varp()->dtypep())) return true;
        // Go back through logic without a clock. Constants, and variables of a loop, do not count.
        bool found = false;
        std::unordered_set<const AstVarScope*> seenps{vscp};
        std::vector<const AstVarScope*> todops{vscp};
        while (!todops.empty()) {
            vscp = todops.back();
            todops.pop_back();
            const auto it = m_writers.find(vscp);
            if (m_valueps.count(vscp)) {
                found = true;
            } else if (it == m_writers.end() || !it->second.front()) {
                if (isFourstate(vscp->varp()->dtypep())) return false;
                found = true;
            } else {
                for (const AstNode* const stmtp : it->second) {
                    const auto readsIt = m_reads.find(stmtp);
                    if (readsIt == m_reads.end()) continue;
                    for (const AstVarScope* const readp : readsIt->second) {
                        if (seenps.insert(readp).second) todops.push_back(readp);
                    }
                }
            }
        }
        return found;
    }

    // VISITORS
    void visit(AstActive* nodep) override {
        VL_RESTORER(m_comb);
        VL_RESTORER(m_static);
        m_comb = nodep->hasCombo();
        m_static = nodep->sentreep()->hasStatic();
        iterateChildren(nodep);
    }
    void visit(AstNodeStmt* nodep) override {
        VL_RESTORER(m_stmtp);
        VL_RESTORER(m_delayed);
        if (m_comb && !m_stmtp) m_stmtp = nodep;
        m_delayed = m_comb && nodep->isTimingControl();
        iterateChildren(nodep);
    }
    void visit(AstVarRef* nodep) override {
        AstVarScope* const vscp = nodep->varScopep();
        if (m_stmtp && nodep->access().isReadOrRW()) m_reads[m_stmtp].push_back(vscp);
        if (!nodep->access().isWriteOrRW()) return;
        // A process writes the inputs of a clocking block, which are variables of Verilator
        if (m_static || m_delayed || (!m_comb && vscp->varp()->isTemp())) m_valueps.insert(vscp);
        std::vector<const AstNode*>& writers = m_writers[vscp];
        if (!m_stmtp) {
            writers.assign(1, nullptr);
        } else if (writers.empty() || (writers.front() && writers.back() != m_stmtp)) {
            writers.push_back(m_stmtp);
        }
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    explicit FirstChangeVisitor(AstNetlist* nodep) {
        iterate(nodep);
        std::vector<AstActive*> activeps;
        nodep->foreach([&](AstActive* activep) { activeps.push_back(activep); });
        for (AstActive* const activep : activeps) {
            AstSenTree* sentreep = activep->sentreep();
            // Only blocks that are written with a list
            std::vector<AstAlways*> alwaysps;
            bool others = false;
            for (AstNode* const procp : activep->procspList()) {
                AstAlways* const alwaysp = VN_CAST(procp, Always);
                if (alwaysp && alwaysp->userList()) {
                    alwaysps.push_back(alwaysp);
                } else {
                    others = true;
                }
            }
            if (alwaysps.empty()) continue;
            // Only lists of levels
            if (sentreep->exists([](const AstSenItem* itemp) {
                    return itemp->edgeType() != VEdgeType::ET_CHANGED || itemp->condp();
                })) {
                continue;
            }
            const bool start = sentreep->exists(
                [&](const AstVarRef* refp) { return !hasValue(refp->varScopep()); });
            if (!start) continue;
            ++m_statStart;
            FileLine* const flp = sentreep->fileline();
            if (others) {
                AstActive* const newp
                    = new AstActive{flp, activep->name(), sentreep->cloneTree(false)};
                sentreep = newp->sentreep();
                newp->senTreeStorep(sentreep);
                for (AstAlways* const alwaysp : alwaysps) newp->addProcsp(alwaysp->unlinkFrBack());
                activep->addNextHere(newp);
            }
            sentreep->addSensesp(new AstSenItem{flp, VEdgeType::ET_CHANGED,
                                                new AstConst{flp, AstConst::BitTrue{}}});
        }
    }
    ~FirstChangeVisitor() override {
        V3Stats::addStat("FirstChange, Lists that run at the start", m_statStart);
    }
};

//######################################################################
// V3FirstChange class functions

void V3FirstChange::firstChangeAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    { FirstChangeVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("firstchange", 0, dumpTreeEitherLevel() >= 3);
}
