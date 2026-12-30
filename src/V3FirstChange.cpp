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
// SENSINIT:
//      A block without a signal that starts it is logic too, but its outputs miss the first
//      value, which an X would show with four states.
//
// Registers with an asynchronous reset or set:
//      At the start such a register follows the level of that signal, like the logic it stands for.
//      The signal has no edge there, so if it is active, the block runs once, and by its own 'if'
//      it takes the branch of the reset. The item '1 iff rst' in the list does that.
//
//      Which edge items are resets shows in the form that synthesis asks for: the block is an 'if'
//      chain, or several, and each reset is a condition of it that its active level makes true.
//      What is left is the clock, or of a list without such, what the chain tests last. A block
//      with other statements that assign something, or without a clock, is left alone.
//
//      This runs before V3Const makes other expressions of the 'if's.
//
// The rest runs just after V3Active, which has made combinational logic of the lists for which that
// is equivalent, so only the others still have a list.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3FirstChange.h"

#include "V3Cfg.h"
#include "V3Const.h"
#include "V3LintRace.h"
#include "V3Stats.h"

#include <algorithm>
#include <set>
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
    // The process that reads each variable, or nullptr if there are several
    std::unordered_map<const AstVarScope*, const AstNodeProcedure*> m_readers;
    std::set<const FileLine*> m_reported;  // To report once what is in several instances
    const AstNodeProcedure* m_procp = nullptr;  // Current process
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

    // SENSINIT
    void checkBlock(const AstActive* activep, AstAlways* alwaysp) {
        if (alwaysp->keyword() != VAlwaysKwd::ALWAYS || !V3LintRace::isLogic(alwaysp)) return;
        if (alwaysp->fileline()->warnIsOff(V3ErrorCode::SENSINIT)) return;
        bool used = false;  // Something else reads a result
        std::unordered_set<const AstVarScope*> writtenps;
        alwaysp->foreach([&](const AstVarRef* refp) {
            const AstVarScope* const vscp = refp->varScopep();
            if (!refp->access().isWriteOrRW() || vscp->varp()->isTemp()) return;
            writtenps.insert(vscp);
            const auto it = m_readers.find(vscp);
            if (vscp->varp()->isPrimaryIO() || vscp->varp()->isSigPublic()) used = true;
            if (it != m_readers.end() && it->second != alwaysp) used = true;
        });
        if (!used) return;
        // With a state of its own it is no combinational logic, e.g. it counts events
        for (const auto& pair : V3Cfg::liveVarScopes(*CfgGraph::build(alwaysp->stmtsp()))) {
            if (writtenps.count(pair.first)) return;
        }
        if (!m_reported.insert(alwaysp->fileline()).second) return;
        std::set<string> names;
        activep->sentreep()->foreach(
            [&](const AstVarRef* refp) { names.insert(refp->varp()->prettyNameQ()); });
        string list;
        for (const string& name : names) list += (list.empty() ? "" : ", ") + name;
        alwaysp->v3warn(SENSINIT,
                        "Block does not run at the start, but only when a signal in its"
                        " sensitivity list changes: "
                            << list << '\n'
                            << alwaysp->warnMore()
                            << "... Until then its outputs may not match the value of the"
                               " signals\n"
                            << alwaysp->warnMore() << "... Suggest 'always_comb'");
    }

    // VISITORS
    void visit(AstActive* nodep) override {
        VL_RESTORER(m_comb);
        VL_RESTORER(m_static);
        m_comb = nodep->hasCombo();
        m_static = nodep->sentreep()->hasStatic();
        iterateChildren(nodep);
    }
    void visit(AstNodeProcedure* nodep) override {
        VL_RESTORER(m_procp);
        m_procp = nodep;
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
        if (nodep->access().isReadOrRW()) {
            if (m_stmtp) m_reads[m_stmtp].push_back(vscp);
            const auto pair = m_readers.emplace(vscp, m_procp);
            if (pair.first->second != m_procp) pair.first->second = nullptr;
        }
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
            if (!start) {
                if (!sentreep->exists([](const AstVarRef*) { return true; })) continue;
                for (AstAlways* const alwaysp : alwaysps) checkBlock(activep, alwaysp);
                continue;
            }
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

class ResetStartVisitor final : public VNVisitor {
    using Items = std::vector<AstSenItem*>;

    // STATE
    VDouble0 m_statResets;  // Number of blocks that follow a reset at the start
    VDouble0 m_statOthers;  // Number of blocks with several edges and another form

    // METHODS
    // Whether another item has the other edge of the signal, which makes it a clock
    static bool hasOtherEdge(const AstSenItem* itemp, const Items& edgeps) {
        return std::any_of(edgeps.begin(), edgeps.end(), [&](const AstSenItem* otherp) {
            return otherp->edgeType() != itemp->edgeType()
                   && otherp->sensp()->sameTree(itemp->sensp());
        });
    }

    // Whether the condition holds because the signal of the item is at its active level
    static bool isTrueIfActive(AstNodeExpr* condp, const AstSenItem* itemp) {
        if (itemp->edgeType() == VEdgeType::ET_BOTHEDGE) return false;
        const AstNodeExpr* signalp = itemp->sensp();
        bool level = itemp->edgeType() == VEdgeType::ET_POSEDGE;
        while (VN_IS(signalp, Not) || VN_IS(signalp, LogNot)) {
            signalp = VN_AS(signalp, NodeUniop)->lhsp();
            level = !level;
        }
        FileLine* const flp = condp->fileline();
        AstIf* const holderp = new AstIf{flp, condp->cloneTree(false)};
        std::vector<AstNode*> foundps;
        holderp->condp()->foreach([&](AstNodeExpr* nodep) {
            if (nodep->sameTree(signalp)) foundps.push_back(nodep);
        });
        for (AstNode* const foundp : foundps) {
            foundp->replaceWith(new AstConst{flp, AstConst::BitTrue{}, level});
            VL_DO_DANGLING(foundp->deleteTree(), foundp);
        }
        const AstConst* const constp
            = foundps.empty() ? nullptr : VN_CAST(V3Const::constifyEdit(holderp->condp()), Const);
        const bool result = constp && constp->isNeqZero();
        VL_DO_DANGLING(holderp->deleteTree(), holderp);
        return result;
    }

    // The statements that may assign something, without the 'begin' around them
    static void addStmts(std::vector<const AstNode*>& stmtps, const AstNode* stmtp) {
        for (; stmtp; stmtp = stmtp->nextp()) {
            if (const AstBegin* const beginp = VN_CAST(stmtp, Begin)) {
                addStmts(stmtps, beginp->stmtsp());
            } else if (!VN_IS(stmtp, InitialStaticStmt)
                       && stmtp->exists([](const AstNodeVarRef* refp) {
                              return refp->access().isWriteOrRW();
                          })) {
                stmtps.push_back(stmtp);
            }
        }
    }

    // The items that an 'if' chain tests ahead of anything else, without the clock
    static Items chainResets(const AstIf* ifp, Items itemps) {
        Items result;
        Items lastps;
        while (ifp) {
            result.insert(result.end(), lastps.begin(), lastps.end());
            lastps.clear();
            Items otherps;
            for (AstSenItem* const itemp : itemps) {
                const bool found
                    = !hasOtherEdge(itemp, itemps) && isTrueIfActive(ifp->condp(), itemp);
                (found ? lastps : otherps).push_back(itemp);
            }
            if (lastps.empty()) break;
            itemps = otherps;
            std::vector<const AstNode*> elseps;
            addStmts(elseps, ifp->elsesp());
            ifp = elseps.size() == 1 ? VN_CAST(elseps[0], If) : nullptr;
        }
        if (!itemps.empty()) result.insert(result.end(), lastps.begin(), lastps.end());
        return result;
    }

    // The resets of a block with these edges in its list: those of each of its 'if' chains
    static Items blockResets(const AstAlways* alwaysp, const Items& edgeps) {
        std::vector<const AstNode*> stmtps;
        addStmts(stmtps, alwaysp->stmtsp());
        if (stmtps.empty()) return {};
        Items result = edgeps;
        for (const AstNode* const stmtp : stmtps) {
            const Items resetps = chainResets(VN_CAST(stmtp, If), edgeps);
            Items keepps;
            for (AstSenItem* const itemp : result) {
                if (std::find(resetps.begin(), resetps.end(), itemp) != resetps.end()) {
                    keepps.push_back(itemp);
                }
            }
            result = keepps;
        }
        return result;
    }

    // VISITORS
    void visit(AstAlways* nodep) override {
        AstSenTree* const sentreep = nodep->sentreep();
        if (!nodep->userList() || !sentreep) return;
        Items edgeps;
        for (AstSenItem* const itemp : sentreep->sensespList()) {
            if (itemp->condp()) return;
            if (itemp->edgeType().anEdge()) edgeps.push_back(itemp);
        }
        if (edgeps.size() < 2) return;
        const Items resetps = blockResets(nodep, edgeps);
        ++(resetps.empty() ? m_statOthers : m_statResets);
        if (resetps.empty()) UINFO(4, "Several edges, but no reset: " << nodep);
        for (const AstSenItem* const itemp : resetps) {
            FileLine* const flp = itemp->fileline();
            AstNodeExpr* condp = itemp->sensp()->cloneTree(false);
            if (itemp->edgeType() == VEdgeType::ET_NEGEDGE) condp = new AstLogNot{flp, condp};
            sentreep->addSensesp(new AstSenItem{flp, VEdgeType::ET_CHANGED,
                                                new AstConst{flp, AstConst::BitTrue{}}, condp});
        }
    }
    void visit(AstNodeExpr*) override {}  // Accelerate
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    explicit ResetStartVisitor(AstNetlist* nodep) { iterate(nodep); }
    ~ResetStartVisitor() override {
        V3Stats::addStat("FirstChange, Blocks with a reset at the start", m_statResets);
        V3Stats::addStat("FirstChange, Blocks with other edges", m_statOthers);
    }
};

//######################################################################
// V3FirstChange class functions

void V3FirstChange::resetStartAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    { ResetStartVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("resetstart", 0, dumpTreeEitherLevel() >= 3);
}

void V3FirstChange::firstChangeAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    { FirstChangeVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("firstchange", 0, dumpTreeEitherLevel() >= 3);
}
