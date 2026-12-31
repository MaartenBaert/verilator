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
//      At the start such a register follows the level of that signal, like the logic it stands
//      for. So what it is reset to is its first value, and no edge for what it clocks.
//
//      Which edge items are resets shows in the form that synthesis asks for: the block is an 'if'
//      chain, or several, and the active level of each reset decides a condition of it. What is
//      left is the clock, or of a list without such, what the chain tests last. A block with other
//      statements that assign something, or without a clock, is left alone. Before V3Const makes
//      other expressions of the 'if's, each reset gets an item '[true] 1 iff rst' as a mark.
//
//      Before V3Timing and V3Delayed convert the blocks, the marks are replaced by a copy of
//      the block, simplified for those levels, which leaves the branches of the resets. It is an
//      AstAlways that is under the sensitivity of 'initial', which nothing else is. Scheduling
//      makes logic of the 'settle' region of it: see V3SchedStart.
//
//      Most copies only load constants. One that uses values reads all of them before it assigns
//      anything, because that is what '<=' means within a block. For that the block must still be
//      as it is in the source, so its copy is made just after V3Active, and V3Split leaves it
//      whole. The others wait, as a second writer of a register hinders the optimizations.
//
// The rest runs just after V3Active, which has made combinational logic of the lists for which
// that is equivalent, so only the others still have a list.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3FirstChange.h"

#include "V3Cfg.h"
#include "V3Const.h"
#include "V3LintRace.h"
#include "V3Stats.h"
#include "V3UniqueNames.h"

#include <algorithm>
#include <memory>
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

// Replace the signal by its level wherever the statement reads it, false if it does not
static bool assume(AstNode* stmtp, const AstNodeExpr* signalp, bool level) {
    while (VN_IS(signalp, Not) || VN_IS(signalp, LogNot)) {
        signalp = VN_AS(signalp, NodeUniop)->lhsp();
        level = !level;
    }
    std::vector<AstNode*> foundps;
    stmtp->foreach([&](AstNodeExpr* nodep) {
        if (nodep->sameTree(signalp)) foundps.push_back(nodep);
    });
    for (AstNode* const foundp : foundps) {
        foundp->replaceWith(new AstConst{foundp->fileline(), AstConst::BitTrue{}, level});
        VL_DO_DANGLING(foundp->deleteTree(), foundp);
    }
    if (!foundps.empty()) return true;
    // Both parts of a conjunction have to hold
    const AstNodeBiop* const biopp = VN_CAST(signalp, NodeBiop);
    if (!biopp
        || !(level ? VN_IS(biopp, And) || VN_IS(biopp, LogAnd)
                   : VN_IS(biopp, Or) || VN_IS(biopp, LogOr))) {
        return false;
    }
    const bool lhs = assume(stmtp, biopp->lhsp(), level);
    return assume(stmtp, biopp->rhsp(), level) || lhs;
}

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

    // Whether the active level of the item decides the condition, and what it is then
    static bool isDecided(bool& value, AstNodeExpr* condp, const AstSenItem* itemp) {
        if (itemp->edgeType() == VEdgeType::ET_BOTHEDGE) return false;
        FileLine* const flp = condp->fileline();
        AstIf* const holderp = new AstIf{flp, condp->cloneTree(false)};
        const bool found
            = assume(holderp, itemp->sensp(), itemp->edgeType() == VEdgeType::ET_POSEDGE);
        const AstConst* const constp
            = found ? VN_CAST(V3Const::constifyEdit(holderp->condp()), Const) : nullptr;
        if (constp) value = constp->isNeqZero();
        VL_DO_DANGLING(holderp->deleteTree(), holderp);
        return constp;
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
            bool value = false;
            for (AstSenItem* const itemp : itemps) {
                // One with an 'iff' does not follow the level, so it is no reset
                const bool found = !itemp->condp() && !hasOtherEdge(itemp, itemps)
                                   && isDecided(value, ifp->condp(), itemp);
                (found ? lastps : otherps).push_back(itemp);
            }
            if (lastps.empty()) break;
            itemps = otherps;
            std::vector<const AstNode*> restps;  // The branch for the other level
            addStmts(restps, value ? ifp->elsesp() : ifp->thensp());
            ifp = restps.size() == 1 ? VN_CAST(restps[0], If) : nullptr;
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
            sentreep->addSensesp(V3FirstChange::newResetMark(flp, condp));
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

class ResetLogicVisitor final {
    // STATE
    V3UniqueNames m_oldNames;  // For names of variables with an old value
    VDouble0 m_statCopies;  // Number of copies made
    VDouble0 m_statReads;  // Number of blocks with a copy that uses values

    // METHODS
    // Whether the block waits, or triggers something. That is for test benches, not for a
    // register.
    static bool isTestbench(const AstNode* nodep) {
        return nodep->exists([](const AstNode* nodep) {
            return nodep->isTimingControl() || VN_IS(nodep, Fork) || VN_IS(nodep, FireEvent);
        });
    }

    // The items of the list that stand for a reset
    static std::vector<AstSenItem*> marks(AstSenTree* senTreep) {
        std::vector<AstSenItem*> resultps;
        for (AstSenItem* const itemp : senTreep->sensespList()) {
            if (itemp->edgeType() == VEdgeType::ET_TRUE) resultps.push_back(itemp);
        }
        return resultps;
    }

    // Whether the block uses a value from before it
    static bool readsValue(const AstAlways* alwaysp) {
        return !V3Cfg::liveVarScopes(*CfgGraph::build(alwaysp->stmtsp())).empty();
    }

    // Make the assignments with '<=' take effect at once, as in logic. To let the statements still
    // read the values from before all of them, also those that come from the registers through
    // other logic, read all values first. What a '=' assigns has no old value. An array is only
    // copied if the block assigns it.
    void convertDelayed(AstAlways* newp) {
        std::vector<AstAssignDly*> assignps;
        newp->foreach([&](AstAssignDly* assignp) { assignps.push_back(assignp); });
        std::unordered_set<const AstVarScope*> delayedps;  // Assigned with '<='
        for (AstAssignDly* const assignp : assignps) {
            assignp->lhsp()->foreach([&](const AstVarRef* refp) {
                if (refp->access().isWriteOrRW()) delayedps.insert(refp->varScopep());
            });
        }
        std::unordered_set<const AstVarScope*> blockingps;  // Assigned otherwise
        newp->foreach([&](const AstVarRef* refp) {
            if (refp->access().isWriteOrRW()) blockingps.insert(refp->varScopep());
        });
        for (const AstVarScope* const vscp : delayedps) blockingps.erase(vscp);
        for (AstAssignDly* const assignp : assignps) {
            assignp->replaceWith(new AstAssign{assignp->fileline(),
                                               assignp->lhsp()->unlinkFrBack(),
                                               assignp->rhsp()->unlinkFrBack()});
            VL_DO_DANGLING(assignp->deleteTree(), assignp);
        }
        std::vector<AstVarRef*> readps;
        newp->foreach([&](AstVarRef* refp) {
            const AstVarScope* const vscp = refp->varScopep();
            if (!refp->access().isReadOnly() || blockingps.count(vscp)) return;
            if (vscp->varp()->isConst()) return;
            if (delayedps.count(vscp) || vscp->dtypep()->skipRefp()->isIntegralOrPacked()) {
                readps.push_back(refp);
            }
        });
        std::unordered_map<const AstVarScope*, AstVarScope*> oldps;  // Variables with old value
        for (AstVarRef* const refp : readps) {
            FileLine* const flp = refp->fileline();
            AstVarScope* const vscp = refp->varScopep();
            AstVarScope*& oldpr = oldps[vscp];
            if (!oldpr) {
                oldpr = v3Global.rootp()->topScopep()->createTemp(m_oldNames.get(vscp->varp()),
                                                                  vscp->varp()->dtypep());
                newp->stmtsp()->addHereThisAsNext(
                    new AstAssign{flp, new AstVarRef{flp, oldpr, VAccess::WRITE},
                                  new AstVarRef{flp, vscp, VAccess::READ}});
            }
            refp->replaceWith(new AstVarRef{flp, oldpr, VAccess::READ});
            VL_DO_DANGLING(refp->deleteTree(), refp);
        }
    }

    // What the block does while the given reset is active and those before it are not, nullptr if
    // nothing
    AstNodeStmt* newBranch(const AstAlways* alwaysp, const std::vector<AstSenItem*>& markps,
                           size_t index, bool& readsr) {
        AstAlways* const tempp = new AstAlways{alwaysp->fileline(), VAlwaysKwd::ALWAYS, nullptr,
                                               alwaysp->stmtsp()->cloneTree(true)};
        // Logic has no delays
        std::vector<AstNode*> delayps;
        tempp->foreach([&](AstNodeAssign* assignp) {
            if (AstNode* const delayp = assignp->timingControlp()) delayps.push_back(delayp);
        });
        for (AstNode* const delayp : delayps) delayp->unlinkFrBack()->deleteTree();
        for (size_t i = 0; i <= index; ++i) assume(tempp, markps[i]->condp(), i == index);
        V3Const::constifyEdit(tempp);
        AstNodeStmt* resultp = nullptr;
        if (tempp->stmtsp() && !isTestbench(tempp)) {
            if (readsValue(tempp)) readsr = true;
            convertDelayed(tempp);
            resultp = tempp->stmtsp()->unlinkFrBackWithNext();
        }
        VL_DO_DANGLING(tempp->deleteTree(), tempp);
        return resultp;
    }

    // What the block does while any reset is active, nullptr if nothing. It does that once if
    // several are, so 'if (rst || !set_n) if (rst) ...; else ...'. The outer condition has all
    // resets for V3SchedStart.
    AstAlways* newCopy(const AstAlways* alwaysp, const std::vector<AstSenItem*>& markps,
                       bool& readsr) {
        if (!alwaysp->stmtsp()) return nullptr;
        FileLine* const flp = alwaysp->fileline();
        AstNodeExpr* anyp = nullptr;
        AstNodeStmt* stmtsp = nullptr;
        for (size_t i = markps.size(); i-- > 0;) {
            AstNodeExpr* const condp = markps[i]->condp();
            AstNodeStmt* const branchp = newBranch(alwaysp, markps, i, readsr);
            stmtsp = anyp ? new AstIf{flp, condp->cloneTreePure(false), branchp, stmtsp} : branchp;
            anyp = anyp ? new AstLogOr{flp, condp->cloneTreePure(false), anyp}
                        : condp->cloneTreePure(false);
        }
        AstAlways* const newp
            = new AstAlways{flp, VAlwaysKwd::ALWAYS, nullptr, new AstIf{flp, anyp, stmtsp}};
        V3Const::constifyEdit(newp);
        if (!newp->stmtsp()) {
            VL_DO_DANGLING(newp->deleteTree(), newp);
            return nullptr;
        }
        return newp;
    }

public:
    // CONSTRUCTORS
    ResetLogicVisitor(AstNetlist* nodep, bool readsOnly)
        : m_oldNames{readsOnly ? "__Vresetold" : "__Vresetlate"} {
        std::vector<AstActive*> activeps;
        nodep->foreach([&](AstActive* activep) { activeps.push_back(activep); });
        for (AstActive* const activep : activeps) {
            const std::vector<AstSenItem*> markps = marks(activep->sentreep());
            if (markps.empty()) continue;
            FileLine* const flp = activep->fileline();
            // The blocks that have their copies, without the marks
            AstSenTree* const senTreep = activep->sentreep()->cloneTree(false);
            for (AstSenItem* const markp : marks(senTreep)) {
                VL_DO_DANGLING(markp->unlinkFrBack()->deleteTree(), markp);
            }
            AstActive* const donep = new AstActive{flp, activep->name(), senTreep};
            donep->senTreeStorep(senTreep);
            AstActive* const copiesp
                = new AstActive{flp, "resetstart",
                                new AstSenTree{flp, new AstSenItem{flp, AstSenItem::Initial{}}}};
            copiesp->senTreeStorep(copiesp->sentreep());

            for (AstNode *procp = activep->procsp(), *nextp; procp; procp = nextp) {
                nextp = procp->nextp();
                const AstAlways* const alwaysp = VN_CAST(procp, Always);
                bool reads = false;
                AstAlways* const copyp = alwaysp ? newCopy(alwaysp, markps, reads) : nullptr;
                if (readsOnly && !reads) {
                    if (copyp) copyp->deleteTree();
                    continue;
                }
                if (reads) ++m_statReads;
                if (copyp) {
                    ++m_statCopies;
                    copiesp->addProcsp(copyp);
                }
                donep->addProcsp(VN_AS(procp->unlinkFrBack(), NodeProcedure));
            }

            for (AstActive* const newp : {copiesp, donep}) {
                if (newp->procsp()) {
                    activep->addNextHere(newp);
                } else {
                    VL_DO_DANGLING(newp->deleteTree(), newp);
                }
            }
            if (!activep->procsp()) VL_DO_DANGLING(activep->unlinkFrBack()->deleteTree(), activep);
        }
    }
    ~ResetLogicVisitor() {
        V3Stats::addStat("FirstChange, Copies of blocks for a reset", m_statCopies);
        V3Stats::addStat("FirstChange, Blocks that a reset loads with values", m_statReads);
    }
};

//######################################################################
// V3FirstChange class functions

AstSenItem* V3FirstChange::newResetMark(FileLine* flp, AstNodeExpr* condp) {
    return new AstSenItem{flp, VEdgeType::ET_TRUE, new AstConst{flp, AstConst::BitTrue{}}, condp};
}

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

void V3FirstChange::resetLogicAll(AstNetlist* nodep, bool readsOnly) {
    UINFO(2, __FUNCTION__ << ":");
    { ResetLogicVisitor{nodep, readsOnly}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("resetlogic", 0, dumpTreeEitherLevel() >= 3);
}
