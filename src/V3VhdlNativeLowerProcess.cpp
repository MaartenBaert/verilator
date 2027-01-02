// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Self-contained VHDL frontend: lowering to the AST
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
//
// Lowers VHDL processes, sensitivity lists and clocked idioms
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Container.h"
#include "V3Error.h"
#include "V3FileLine.h"
#include "V3FirstChange.h"
#include "V3Graph.h"
#include "V3Hasher.h"
#include "V3Stats.h"
#include "V3VhdlFlow.h"
#include "V3VhdlNativeLower.h"
#include "V3VhdlNativeLowerImpl.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vhdlnative {

namespace {

//######################################################################
// What the statements of a process do

using VarBits = std::unordered_map<AstVar*, VIntervalSet<uint64_t>>;
//! Values of one-bit variables that are known in the runs being looked at
using KnownValues = std::unordered_map<const AstVar*, bool>;
//! Value of a one-bit variable: 0, 1, or -1 if it is not known
using ValueOf = std::function<int(const AstVar*)>;

//! Bits of its variable a reference selects; `exact` is false when that is an upper bound
VIntervalSet<uint64_t> refBits(AstVarRef* refp, bool& exact) {
    int lsb = 0;
    int width = 0;
    exact = selectedBits(refp, lsb, width);
    return {static_cast<uint64_t>(lsb), static_cast<uint64_t>(lsb) + std::max(width, 1)};
}

//! Value of a condition as far as constants and known variables decide it: 0, 1, or -1
int constantCondition(const AstNodeExpr* exprp, const ValueOf& valueOf) {
    if (const AstConst* const constp = VN_CAST(exprp, Const)) {
        if (constp->num().isFourState() || constp->num().isDouble()) return -1;
        return constp->num().isEqZero() ? 0 : 1;
    }
    if (const AstVarRef* const refp = VN_CAST(exprp, VarRef)) return valueOf(refp->varp());
    if (VN_IS(exprp, LogNot) || (VN_IS(exprp, Not) && exprp->width() == 1)) {
        const int value = constantCondition(VN_AS(exprp, NodeUniop)->lhsp(), valueOf);
        return value < 0 ? -1 : !value;
    }
    const AstNodeBiop* const biopp = VN_CAST(exprp, NodeBiop);
    if (!biopp) return -1;
    bool constant = false;
    if (VN_IS(biopp->lhsp(), Const) && VN_IS(biopp->rhsp(), Const)
        && Lowering::constantBit(const_cast<AstNodeExpr*>(exprp), constant)) {
        return constant;
    }
    const bool andOp = VN_IS(exprp, And) || VN_IS(exprp, LogAnd);
    const bool orOp = VN_IS(exprp, Or) || VN_IS(exprp, LogOr);
    const bool eqOp = VN_IS(exprp, Eq) || VN_IS(exprp, EqCase);
    const bool neqOp = VN_IS(exprp, Neq) || VN_IS(exprp, NeqCase);
    if (!andOp && !orOp && !eqOp && !neqOp) return -1;
    // Of a wider operand, a value of 1 only tells that it is not zero
    const bool bits = biopp->lhsp()->width() == 1 && biopp->rhsp()->width() == 1;
    if (!bits && !VN_IS(exprp, LogAnd) && !VN_IS(exprp, LogOr)) return -1;
    const int lhs = constantCondition(biopp->lhsp(), valueOf);
    const int rhs = constantCondition(biopp->rhsp(), valueOf);
    if (andOp) return lhs == 0 || rhs == 0 ? 0 : lhs == 1 && rhs == 1 ? 1 : -1;
    if (orOp) return lhs == 1 || rhs == 1 ? 1 : lhs == 0 && rhs == 0 ? 0 : -1;
    if (lhs < 0 || rhs < 0) return -1;
    return (lhs == rhs) == eqOp;
}
int constantCondition(const AstNodeExpr* exprp, const KnownValues& known) {
    return constantCondition(exprp, [&](const AstVar* varp) {
        const auto it = known.find(varp);
        return it == known.end() ? -1 : static_cast<int>(it->second);
    });
}

//! Whether a node is a name in another unit, which already has its type but is not linked yet
bool isExternalName(const AstNode* nodep) {
    return nodep->dtypep() && (VN_IS(nodep, Dot) || VN_IS(nodep, ParseRef));
}

//! Where the name in the source starts in that of a variable, npos if it has none there
std::size_t sourceNameAt(const std::string& name) {
    if (!VString::startsWith(name, "__V")) return 0;
    // As the declarations of a process, a block, a generate statement, an entity and a package in
    // one of these are mangled
    for (const std::string prefix :
         {"__Vvar_", "__Vblk_", "__Vgen_", "__Vprc_", "__Vext_", "__Vpkg_"}) {
        if (!VString::startsWith(name, prefix)) continue;
        const std::size_t pos = name.find("__", prefix.size());
        if (pos != std::string::npos) return pos + 2;
    }
    return std::string::npos;
}

//! The name of a variable as the source has it
std::string sourceName(const AstVar* varp) {
    const std::string name = varp->prettyName();
    const std::size_t pos = sourceNameAt(name);
    return pos && pos != std::string::npos ? "'" + name.substr(pos) + "'" : varp->prettyNameQ();
}

//! Whether an assignment gives a signal the value it has
bool isHold(const AstNodeAssign* assignp) {
    const AstVarRef* const lhsp = VN_CAST(assignp->lhsp()->baseFromp(true), VarRef);
    const AstVarRef* const rhsp = VN_CAST(assignp->rhsp()->baseFromp(true), VarRef);
    if (!lhsp || !rhsp || lhsp->varp() != rhsp->varp()) return false;
    AstNodeExpr* const targetp = assignp->lhsp()->cloneTree(false);
    VN_AS(targetp->baseFromp(true), VarRef)->access(VAccess::READ);
    const bool same = targetp->sameTree(assignp->rhsp());
    targetp->deleteTree();
    return same;
}

//######################################################################
// Follow a process body in execution order, to find which statements run, what they read before
// assigning it and what some path leaves unassigned
//
// The walk keeps the values that conditions gave to one-bit variables, as in
// `v := rising_edge(clk); if v then`, and joins the paths that meet after a branch, after a loop
// and at the end of a jump block. What it finds about each statement can be asked afterwards, as
// long as the statements do not change.
//
// A signal that is assigned to itself keeps its value, as if the path had not assigned it. This
// only matters where it takes the place of an assignment before it, or if something else drives
// the signal too, which is not known yet here: see Design::Hold.

class BodyVisitor final : public VNVisitorConst {
public:
    // TYPES
    using IsVariable = std::function<bool(const AstVar*)>;

private:
    //! What the current path did with a variable or signal
    struct Use final {
        VIntervalSet<uint64_t> assigned;  // Bits assigned, and not told to keep their value since
        int value = -1;  // Of a one-bit variable, -1 if it is not known
        // What may have happened on some way here
        bool early = false;  // Read before being assigned
        bool driven = false;  // A signal in m_selfps got a value
        bool derived = false;  // A variable got its value from signals
        void addFacts(const Use& that) {
            early |= that.early;
            driven |= that.driven;
            derived |= that.derived;
        }
        //! Whether statements may find anything else if they start from this after `before`
        bool matters(const Use& before) const {
            return early != before.early || driven != before.driven || derived != before.derived
                   || !before.assigned.minus(assigned).empty();
        }
    };
    using Flow = VhdlFlow<const AstVar*, Use>;

    // STATE
    const bool m_auditing;  // Look at the logic only, without the messages
    bool m_pure = true;  // The body only computes and assigns, apart from messages
    bool m_timed = false;  // It reads the time
    bool m_highZ = false;  // It has a high-impedance value, so it may be a tristate driver
    bool m_accumulates = false;  // The next run starts from other values than this one did
    bool m_inTarget = false;  // Under the target of an assignment
    bool m_live = true;  // Some run gets here
    bool m_ended = false;  // The current path ended the simulation
    std::vector<AstVarRef*> m_targetps;  // References the current assignment writes
    Flow m_flow;  // What the current path did
    std::unordered_map<const AstNode*, Flow::Meeting> m_exits;  // Of the loops and jump blocks
    const AstLoop* m_loopp = nullptr;  // The innermost enclosing loop
    std::unordered_set<AstVar*> m_selfps;  // Signals that the body assigns to themselves
    const IsVariable m_isVariable;  // Not a signal; only for the runs between clock edges
    const BodyVisitor* const m_offp;  // Those runs, if these are others
    std::unordered_set<const AstVarRef*> m_keptps;  // In the value of a hold
    std::unordered_set<const AstNode*> m_derivedps;  // Assignments of a value from signals
    std::unordered_set<const AstNode*> m_cancelps;  // Holds that may come after an assignment
    std::unordered_set<AstVar*> m_signalps;  // Signals the body drives
    std::unordered_set<AstVar*> m_variableps;  // Variables and temporaries the body assigns
    std::unordered_set<AstVar*> m_readps;  // Everything the body reads
    VarBits m_written;  // Bits the body may assign
    VarBits m_early;  // Bits the body may read before assigning them
    std::unordered_set<const AstNode*> m_liveps;  // Statements that some run gets to
    std::unordered_map<const AstNode*, int> m_takens;  // Index of the branch, -1 if it varies

    // METHODS
    //! Keep the value that a variable gets
    void setValue(const AstVarRef* refp, int value) {
        if (refp->width() != 1 || m_flow[refp->varp()].value == value) return;
        m_flow.change(refp->varp()).value = value;
    }
    int condition(const AstNodeExpr* exprp) const {
        return constantCondition(exprp, [this](const AstVar* varp) { return m_flow[varp].value; });
    }
    //! Forget the values of what these statements write
    void forgetWritten(AstNode* nodesp) {
        nodesp->foreachAndNext([this](const AstVarRef* refp) {
            if (refp->access().isWriteOrRW()) setValue(refp, -1);
        });
    }
    void statements(AstNode* stmtsp) {
        for (; stmtsp && m_live; stmtsp = stmtsp->nextp()) {
            m_liveps.insert(stmtsp);
            iterateConst(stmtsp);
        }
    }
    //! Keep what all paths did, and what any of them may have done
    static void join(const AstVar*, Use& joined, const Use& use, bool first) {
        if (first) {
            joined = use;
            return;
        }
        joined.assigned = joined.assigned.minus(joined.assigned.minus(use.assigned));
        if (joined.value != use.value) joined.value = -1;
        joined.addFacts(use);
    }
    //! The current path is one of these
    void addPath(Flow::Meeting& meeting) {
        if (!m_ended) m_flow.meet(meeting, join);
    }
    //! Continue where these paths meet, which nothing gets to if there are none
    void finish(Flow::Meeting meeting) {
        m_live = meeting.reached();
        m_flow.finish(std::move(meeting), join);
    }
    static AstNode* selectorOf(const AstNode* nodep) {
        if (const AstIf* const ifp = VN_CAST(nodep, If)) return ifp->condp();
        return VN_AS(nodep, Case)->exprp();
    }
    //! The branch that runs, as an index into branchesOf, or -1 if this is not known
    int takenBranch(const AstNode* nodep) const {
        const AstNodeExpr* const selectorp = VN_AS(selectorOf(nodep), NodeExpr);
        const int value = condition(selectorp);
        if (value < 0 || VN_IS(nodep, If)) return value;
        if (selectorp->width() != 1) return -1;
        int taken = -1;
        int index = 0;
        for (const AstCaseItem* itemp = VN_AS(nodep, Case)->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), CaseItem), ++index) {
            if (itemp->isDefault()) taken = index;
            for (const AstNode* choicep = itemp->condsp(); choicep; choicep = choicep->nextp()) {
                const int choice = condition(VN_AS(choicep, NodeExpr));
                if (choice < 0) return -1;
                if (choice == value) return index;
            }
        }
        return taken;
    }
    //! Follow the branches of an `if` or `case` that may run from the present state
    void iterateBranches(const AstNode* nodep) {
        const int taken = takenBranch(nodep);
        const auto pair = m_takens.emplace(nodep, taken);
        if (pair.first->second != taken) pair.first->second = -1;
        const std::vector<AstNode*> stmtps = branchesOf(nodep);
        if (taken >= 0) {
            statements(stmtps[taken]);
            return;
        }
        iterateConst(selectorOf(nodep));
        // The choices of a case cover every value of the selector (IEEE 1076-2008 10.9)
        if (stmtps.empty()) return;
        Flow::Meeting meeting = m_flow.start();
        for (AstNode* const stmtp : stmtps) {
            VL_RESTORER(m_ended);
            m_live = true;
            statements(stmtp);
            if (m_live) addPath(meeting);
            m_flow.rewind(meeting);
        }
        finish(std::move(meeting));
    }
    void finishExits(const AstNode* nodep) {
        const auto it = m_exits.find(nodep);
        Flow::Meeting meeting = std::move(it->second);
        m_exits.erase(it);
        finish(std::move(meeting));
    }

    // VISITORS
    void visit(AstVarRef* nodep) override {
        if (nodep->access().isWriteOrRW()) {
            if (!m_inTarget) {
                m_pure = false;
                setValue(nodep, -1);
            }
            m_targetps.push_back(nodep);
            return;
        }
        m_readps.insert(nodep->varp());
        bool exact = false;
        VIntervalSet<uint64_t> bits = refBits(nodep, exact);
        // A signal keeps the value from before the run, only a variable changes at once
        const Use& use = m_flow[nodep->varp()];
        if (!m_signalps.count(nodep->varp())) bits = bits.minus(use.assigned);
        if (bits.empty()) return;
        m_early[nodep->varp()].add(bits);
        if (!use.early) m_flow.change(nodep->varp()).early = true;
    }
    void visit(AstNodeAssign* nodep) override {
        if (nodep->timingControlp() || !(VN_IS(nodep, Assign) || VN_IS(nodep, AssignDly))) {
            m_pure = false;
            forgetWritten(nodep->lhsp());
            return;
        }
        iterateConst(nodep->rhsp());
        {
            VL_RESTORER(m_inTarget);
            m_inTarget = true;
            iterateConst(nodep->lhsp());
        }
        const bool hold = VN_IS(nodep, AssignDly) && isHold(nodep);
        const bool derived = m_isVariable && nodep->rhsp()->exists([this](const AstVarRef* refp) {
            return m_flow[refp->varp()].derived
                   || (!refp->varp()->isParam() && !m_isVariable(refp->varp()));
        });
        if (derived) m_derivedps.insert(nodep);
        for (AstVarRef* const refp : m_targetps) {
            AstVar* const varp = refp->varp();
            (VN_IS(nodep, AssignDly) ? m_signalps : m_variableps).insert(varp);
            bool exact = false;
            const VIntervalSet<uint64_t> bits = refBits(refp, exact);
            m_written[varp].add(bits);
            Use& use = m_flow.change(varp);
            if (VN_IS(nodep, Assign)) {
                if (use.early) m_accumulates = true;
                if (derived || nodep->lhsp() == refp) use.derived = derived;
            } else if (hold) {
                if (use.driven) m_cancelps.insert(nodep);
            } else if (m_selfps.count(varp)) {
                use.driven = true;
            }
            if (hold) {
                use.assigned = use.assigned.minus(bits);
            } else if (exact) {
                use.assigned.add(bits);
            }
            if (VN_IS(nodep, Assign) && refp->width() == 1) {
                setValue(refp, nodep->lhsp() == refp ? condition(nodep->rhsp()) : -1);
            }
        }
        m_targetps.clear();
    }
    void visit(AstIf* nodep) override { iterateBranches(nodep); }
    void visit(AstCase* nodep) override { iterateBranches(nodep); }
    void visit(AstLoop* nodep) override {
        VL_RESTORER(m_loopp);
        m_loopp = nodep;
        if (nodep->stmtsp()) forgetWritten(nodep->stmtsp());
        m_exits.emplace(nodep, m_flow.start());
        statements(nodep->stmtsp());
        // One iteration may read what the one before left
        bool again = false;
        m_flow.foreachChange(m_exits.at(nodep),
                             [&](const AstVar*, const Use& before, const Use& use) {
                                 again = again || use.matters(before);
                             });
        if (again) statements(nodep->stmtsp());
        std::vector<std::pair<const AstVar*, Use>> uses;
        m_flow.foreachChange(
            m_exits.at(nodep),
            [&](const AstVar* varp, const Use&, const Use& use) { uses.emplace_back(varp, use); });
        finishExits(nodep);
        for (const auto& entry : uses) m_flow.change(entry.first).addFacts(entry.second);
    }
    void visit(AstLoopTest* nodep) override {
        const int value = condition(nodep->condp());
        if (value < 0) iterateConst(nodep->condp());
        if (value <= 0) addPath(m_exits.at(m_loopp));
        if (value == 0) m_live = false;
    }
    void visit(AstJumpBlock* nodep) override {
        m_exits.emplace(nodep, m_flow.start());
        statements(nodep->stmtsp());
        if (m_live) addPath(m_exits.at(nodep));
        finishExits(nodep);
    }
    void visit(AstJumpGo* nodep) override {
        addPath(m_exits.at(nodep->blockp()));
        m_live = false;
    }
    void visit(AstComment*) override {}
    //! The next text of a line, which a procedure of textio computes
    void visit(AstSFormat* nodep) override {
        AstVarRef* const refp = VN_CAST(nodep->lhsp(), VarRef);
        if (m_auditing || !refp) {
            visit(static_cast<AstNodeStmt*>(nodep));
            return;
        }
        iterateConst(nodep->fmtp());
        m_variableps.insert(refp->varp());
        bool exact = false;
        const VIntervalSet<uint64_t> bits = refBits(refp, exact);
        m_written[refp->varp()].add(bits);
        Use& use = m_flow.change(refp->varp());
        if (use.early) m_accumulates = true;
        use.assigned.add(bits);
        use.value = isClear(nodep) ? 0 : -1;
    }
    void visit(AstNodeStmt* nodep) override {
        forgetWritten(nodep);
        nodep->foreach([this](const AstNodeStmt* stmtp) { m_liveps.insert(stmtp); });
        // A message, or the end of the simulation, is no logic
        if (isMessage(nodep)) {
            if (!VN_IS(nodep, Display)) m_ended = true;
            if (!m_auditing) iterateChildrenConst(nodep);
            return;
        }
        m_pure = false;
    }
    void visit(AstExprStmt* nodep) override {
        if (m_auditing) {
            visit(static_cast<AstNode*>(nodep));
            return;
        }
        statements(nodep->stmtsp());
        iterateConst(nodep->resultp());
    }
    void visit(AstTime*) override { m_timed = true; }
    void visit(AstTimeD*) override { m_timed = true; }
    void visit(AstConst* nodep) override {
        if (nodep->num().hasZ()) m_highZ = true;
    }
    void visit(AstBufIf1*) override { m_highZ = true; }
    void visit(AstNode* nodep) override {
        const bool pure = nodep->isPure() || (!m_auditing && onlyReports(nodep));
        if (!pure || !nodep->isPredictOptimizable() || isExternalName(nodep)) m_pure = false;
        iterateChildrenConst(nodep);
    }

    //! The branch of a statement that all of these runs take, -1 if it varies
    int takenOf(const AstNode* nodep) const {
        const auto it = m_takens.find(nodep);
        return it == m_takens.end() ? -1 : it->second;
    }

public:
    // CONSTRUCTORS
    //! Follow the runs that start with these values of variables
    explicit BodyVisitor(AstNode* stmtsp, bool auditing = false, const KnownValues& known = {},
                         const IsVariable& isVariable = nullptr, const BodyVisitor* offp = nullptr)
        : m_auditing{auditing}
        , m_isVariable{isVariable}
        , m_offp{offp} {
        if (stmtsp) {
            stmtsp->foreachAndNext([this](const AstAssignDly* assignp) {
                if (!isHold(assignp)) return;
                m_selfps.insert(VN_AS(assignp->lhsp()->baseFromp(true), VarRef)->varp());
                assignp->rhsp()->foreach([this](const AstVarRef* refp) { m_keptps.insert(refp); });
            });
        }
        for (const auto& entry : known) m_flow.change(entry.first).value = entry.second;
        statements(stmtsp);
    }
    ~BodyVisitor() override = default;

    // ACCESSORS
    const std::unordered_set<AstVar*>& signalps() const { return m_signalps; }
    const std::unordered_set<AstVar*>& variableps() const { return m_variableps; }
    const std::unordered_set<AstVar*>& readps() const { return m_readps; }
    const VarBits& written() const { return m_written; }
    const VarBits& early() const { return m_early; }
    bool isFollowed() const { return m_pure && !m_timed; }
    bool isPure() const { return isFollowed() && !m_highZ; }
    //! Whether another run with the same signals leaves everything as it is
    bool isRepeatable() const { return isPure() && !m_accumulates; }
    //! Whether every path assigns all bits of the signal that any path does
    bool assigns(AstVar* varp) const {
        const VIntervalSet<uint64_t>& assigned = m_flow[varp].assigned;
        return !assigned.empty() && m_written.at(varp).minus(assigned).empty();
    }
    //! Whether a statement assigns the signal to itself
    bool holds(AstVar* varp) const { return m_selfps.count(varp) != 0; }
    //! The variable to name in a message about those that `f` holds for, null if there are none:
    //! the first one that the source has, or else of all
    static AstVar* firstOf(const std::unordered_set<AstVar*>& varps,
                           const std::function<bool(AstVar*)>& f) {
        const auto isInternal = [](const AstVar* varp) {  //
            return sourceNameAt(varp->name()) == std::string::npos;
        };
        AstVar* resultp = nullptr;
        for (AstVar* const varp : varps) {
            if (!f(varp)) continue;
            if (resultp) {
                const bool internal = isInternal(varp);
                if (internal != isInternal(resultp) ? internal : !AstVarLess{}(varp, resultp)) {
                    continue;
                }
            }
            resultp = varp;
        }
        return resultp;
    }
    //! A signal that some path leaves as it is, null if none
    AstVar* latchp() const {
        return firstOf(m_signalps, [this](AstVar* varp) { return !assigns(varp); });
    }
    //! A variable that is read before it is assigned, and so keeps its value, null if none
    AstVar* storagep() const {
        return firstOf(m_variableps, [this](AstVar* varp) { return m_early.count(varp) != 0; });
    }
    //! The statements of the branches of an `if` or `case`, or none for another statement
    static std::vector<AstNode*> branchesOf(const AstNode* nodep) {
        if (const AstIf* const ifp = VN_CAST(nodep, If)) return {ifp->elsesp(), ifp->thensp()};
        std::vector<AstNode*> stmtps;
        if (const AstCase* const casep = VN_CAST(nodep, Case)) {
            for (const AstCaseItem* itemp = casep->itemsp(); itemp;
                 itemp = VN_AS(itemp->nextp(), CaseItem)) {
                stmtps.push_back(itemp->stmtsp());
            }
        }
        return stmtps;
    }
    //! Whether this prints to the standard output or ends the simulation
    static bool isMessage(const AstNode* nodep) {
        if (const AstDisplay* const displayp = VN_CAST(nodep, Display)) return !displayp->filep();
        return endsRun(nodep);
    }
    static bool endsRun(const AstNode* nodep) {
        return VN_IS(nodep, Stop) || VN_IS(nodep, Finish);
    }
    //! Whether this empties a line
    static bool isClear(const AstSFormat* nodep) {
        return !nodep->fmtp()->exprsp() && nodep->fmtp()->text().empty();
    }
    //! Whether every run that starts with an empty line also leaves it empty, if the visitor
    //! was told that it starts so
    bool leavesEmpty(const AstVar* linep) const { return m_flow[linep].value == 0; }
    //! Whether what each run drives only depends on what other statements drive, and on the
    //! value it had if some path keeps that. Messages do not matter, nor does what they need the
    //! time for.
    bool isLogic(AstNode* stmtsp) const {
        return m_pure && !storagep() && !(m_timed && drivesTime(stmtsp))
               && std::none_of(m_signalps.begin(), m_signalps.end(),
                               [this](AstVar* varp) { return m_variableps.count(varp); });
    }

    // METHODS
    //! Whether an assignment that runs takes a value from signals, for an `isVariable`
    bool isDerived(const AstNodeAssign* assignp) const { return m_derivedps.count(assignp) != 0; }
    //! Whether a statement only gives a signal the value that it has in any case, between the
    //! clock edges. With another driver it does more, see Design::Hold.
    bool isIdle(const AstNode* nodep) const {
        const AstAssignDly* const assignp = VN_CAST(nodep, AssignDly);
        return assignp && m_liveps.count(nodep) && !m_cancelps.count(nodep) && isHold(assignp)
               && (m_offp ? m_offp->isIdle(nodep) : m_isVariable != nullptr);
    }
    //! Whether a reference only reads the value that an assignment lets a signal keep
    bool isKept(const AstVarRef* refp) const { return m_keptps.count(refp) != 0; }
    //! Whether some run gets to a statement
    bool runs(const AstNode* stmtp) const { return m_liveps.count(stmtp) != 0; }
    //! Visit the references and external names of these of the statements that run, which are in
    //! the body
    void foreachLive(AstNode* nodep, const std::unordered_set<const AstNode*>& stmtps,
                     const std::function<void(AstNode*)>& f) const {
        for (; nodep; nodep = nodep->nextp()) {
            if (VN_IS(nodep, NodeStmt) && !stmtps.count(nodep)) continue;
            const int taken = takenOf(nodep);
            if (taken >= 0) {
                foreachLive(branchesOf(nodep)[taken], stmtps, f);
                continue;
            }
            if (VN_IS(nodep, VarRef) || isExternalName(nodep)) {
                f(nodep);
                continue;
            }
            for (AstNode* const childp :
                 {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
                if (childp) foreachLive(childp, stmtps, f);
            }
        }
    }
    //! Visit the assignments that run until one is accepted
    bool anyLiveAssign(AstNode* nodep, const std::function<bool(AstNodeAssign*)>& f) const {
        bool found = false;
        for (; nodep && !found; nodep = nodep->nextp()) {
            if (!m_liveps.count(nodep)) continue;
            if (AstNodeAssign* const assignp = VN_CAST(nodep, NodeAssign)) {
                found = f(assignp);
            } else {
                found
                    = anyBranch(nodep, [&](AstNode* stmtsp) { return anyLiveAssign(stmtsp, f); });
            }
        }
        return found;
    }
    //! Whether a statement does more than compute intermediate values. `storedps` holds the
    //! variables whose value outlives a run.
    bool hasEffect(AstNode* nodep, const std::unordered_set<const AstVar*>& storedps) const {
        if (VN_IS(nodep, Comment) || !m_liveps.count(nodep)) return false;
        return hasOwnEffect(nodep, storedps)
               || anyBranch(nodep, [&](AstNode* stmtsp) { return anyEffect(stmtsp, storedps); });
    }
    //! The same for one that runs, without the statements in it
    bool hasOwnEffect(AstNode* nodep, const std::unordered_set<const AstVar*>& storedps) const {
        if (VN_IS(nodep, Comment) || VN_IS(nodep, JumpGo) || VN_IS(nodep, Loop)
            || VN_IS(nodep, JumpBlock)) {
            return false;
        }
        if (const AstIf* const ifp = VN_CAST(nodep, If)) return !onlyReports(ifp->condp());
        if (const AstCase* const casep = VN_CAST(nodep, Case)) return !onlyReports(casep->exprp());
        if (const AstLoopTest* const testp = VN_CAST(nodep, LoopTest)) {
            return !onlyReports(testp->condp());
        }
        const AstNodeAssign* const assignp = VN_CAST(nodep, NodeAssign);
        if (!assignp || assignp->timingControlp()) return true;
        if (VN_IS(assignp, AssignDly)) return !isIdle(assignp);
        return !VN_IS(assignp, Assign) || !onlyReports(assignp->rhsp())
               || assignp->lhsp()->exists([&](const AstVarRef* refp) {
                      return refp->access().isWriteOrRW() && storedps.count(refp->varp());
                  });
    }
    //! Whether an expression does nothing but give a value, apart from the report of an error in
    //! it, such as a division by zero. Without a use of the value there is no error either.
    static bool onlyReports(AstNode* exprp) {
        if (exprp->isPure()) return true;
        if (AstExprStmt* const stmtp = VN_CAST(exprp, ExprStmt)) {
            return onlyReports(stmtp->resultp());
        }
        bool any = false;  // An operand is why it is not pure
        for (AstNode* childp : {exprp->op1p(), exprp->op2p(), exprp->op3p(), exprp->op4p()}) {
            for (; childp; childp = childp->nextp()) {
                if (childp->isPure()) continue;
                if (!onlyReports(childp)) return false;
                any = true;
            }
        }
        return any;
    }
    //! The statements that run and that an effect depends on: those with one, those around them,
    //! and those that compute what any of these read. The others may as well not run, so the
    //! process does not follow what they read. That a value is held in a temporary, or in a
    //! variable of the source, before a clock edge that reads it, then makes no difference.
    std::unordered_set<const AstNode*>
    neededStmts(AstNode* stmtsp, const std::unordered_set<const AstVar*>& storedps) const {
        return neededStmts(stmtsp, [&](AstNode* nodep) { return hasOwnEffect(nodep, storedps); });
    }
    //! The same for the values only, or for the messages only, also those in called functions
    std::unordered_set<const AstNode*> neededStmts(AstNode* stmtsp, bool messages) const {
        return neededStmts(stmtsp, [&](AstNode* nodep) {
            // The next text of a line matters if it is read
            if (!messages) {
                return !isMessage(nodep) && !VN_IS(nodep, SFormat) && hasOwnEffect(nodep, {});
            }
            bool found = false;
            foreachOwn<AstNode>(nodep,
                                [&](const AstNode* subp) { found = found || isMessage(subp); });
            return found;
        });
    }
    std::unordered_set<const AstNode*>
    neededStmts(AstNode* stmtsp, const std::function<bool(AstNode*)>& isRoot) const {
        std::unordered_map<const AstNode*, AstNode*> outerps;  // The statement around each
        std::unordered_map<const AstVar*, std::vector<AstNode*>> writerps;
        // The tests and jumps that decide how far a loop or a jump block runs
        std::unordered_map<const AstNode*, std::vector<AstNode*>> exitps;
        std::vector<AstNode*> todo;
        std::unordered_set<const AstNode*> neededps;
        const auto need = [&](AstNode* nodep) {
            if (nodep && neededps.insert(nodep).second) todo.push_back(nodep);
        };
        const std::function<void(AstNode*, AstNode*, AstNode*)> collect
            = [&](AstNode* nodep, AstNode* outerp, AstNode* loopp) {
                  for (; nodep; nodep = nodep->nextp()) {
                      if (!m_liveps.count(nodep)) continue;
                      outerps.emplace(nodep, outerp);
                      if (isRoot(nodep)) need(nodep);
                      // Also in a function that it calls
                      foreachOwnRef(nodep, [&](const AstVarRef* refp) {
                          if (!refp->access().isWriteOrRW()) return;
                          std::vector<AstNode*>& stmtps = writerps[refp->varp()];
                          if (stmtps.empty() || stmtps.back() != nodep) stmtps.push_back(nodep);
                      });
                      if (VN_IS(nodep, LoopTest)) {
                          exitps[loopp].push_back(nodep);
                      } else if (const AstJumpGo* const gop = VN_CAST(nodep, JumpGo)) {
                          exitps[gop->blockp()].push_back(nodep);
                      }
                      anyBranch(nodep, [&](AstNode* innerp) {
                          collect(innerp, nodep, VN_IS(nodep, Loop) ? nodep : loopp);
                          return false;
                      });
                  }
              };
        collect(stmtsp, nullptr, nullptr);
        while (!todo.empty()) {
            AstNode* const nodep = todo.back();
            todo.pop_back();
            // Another statement may have some in it, which belong to it
            if (branchesOf(nodep).empty() && !VN_IS(nodep, Loop) && !VN_IS(nodep, JumpBlock)) {
                nodep->foreach([&](const AstNodeStmt* innerp) {
                    if (m_liveps.count(innerp)) neededps.insert(innerp);
                });
            }
            need(outerps.at(nodep));
            const auto exitIt = exitps.find(nodep);
            if (exitIt != exitps.end()) {
                for (AstNode* const exitp : exitIt->second) need(exitp);
            }
            // Of one with other statements in it, this is what it reads itself
            foreachOwnRef(nodep, [&](const AstVarRef* refp) {
                if (!refp->access().isReadOrRW()) return;
                const auto it = writerps.find(refp->varp());
                if (it == writerps.end()) return;
                for (AstNode* const writerp : it->second) need(writerp);
                writerps.erase(it);
            });
        }
        return neededps;
    }
    bool anyEffect(AstNode* stmtsp, const std::unordered_set<const AstVar*>& storedps) const {
        for (; stmtsp; stmtsp = stmtsp->nextp()) {
            if (hasEffect(stmtsp, storedps)) return true;
        }
        return false;
    }
    //! Visit the nodes that the values of the signals depend on, which a message does not
    void foreachValue(AstNode* stmtsp, const std::function<void(const AstNode*)>& f) const {
        for (const AstNode* const nodep : neededStmts(stmtsp, false)) {
            foreachOwn<AstNode>(nodep, f);
        }
    }
    //! Leave out the statements that are not among these
    static void prune(AstNode* nodep, const std::unordered_set<const AstNode*>& stmtps) {
        while (nodep) {
            AstNode* const nextp = nodep->nextp();
            if (!stmtps.count(nodep)) {
                nodep->unlinkFrBack()->deleteTree();
            } else if (AstLoop* const loopp = VN_CAST(nodep, Loop)) {
                prune(loopp->stmtsp(), stmtps);
            } else if (AstJumpBlock* const blockp = VN_CAST(nodep, JumpBlock)) {
                prune(blockp->stmtsp(), stmtps);
            } else {
                for (AstNode* const stmtsp : branchesOf(nodep)) prune(stmtsp, stmtps);
            }
            nodep = nextp;
        }
    }
    //! Leave out the statements that never run
    void removeDead(AstNode* nodep) const {
        while (nodep) {
            AstNode* nextp = nodep->nextp();
            const int taken = takenOf(nodep);
            if (!m_liveps.count(nodep)) {
                nodep->unlinkFrBack()->deleteTree();
            } else if (taken >= 0) {
                if (AstNode* const keptp = branchesOf(nodep)[taken]) {
                    nodep->addNextHere(keptp->unlinkFrBackWithNext());
                    nextp = keptp;
                }
                nodep->unlinkFrBack()->deleteTree();
            } else {
                anyBranch(nodep, [&](AstNode* stmtsp) {
                    removeDead(stmtsp);
                    return false;
                });
            }
            nodep = nextp;
        }
    }

private:
    //! Whether the signals that the body drives depend on the time
    bool drivesTime(AstNode* stmtsp) const {
        bool found = false;
        foreachValue(stmtsp, [&](const AstNode* nodep) {
            if (VN_IS(nodep, Time) || VN_IS(nodep, TimeD)) found = true;
        });
        return found;
    }
    void foreachOwnRef(const AstNode* nodep,
                       const std::function<void(const AstVarRef*)>& f) const {
        foreachOwn<AstVarRef>(nodep, f);
    }
    //! Visit the nodes of a type in a statement, without those of the statements in it
    template <typename T_Node>
    void foreachOwn(const AstNode* nodep, const std::function<void(const T_Node*)>& f) const {
        if (VN_IS(nodep, Loop) || VN_IS(nodep, JumpBlock) || takenOf(nodep) >= 0) return;
        if (!VN_IS(nodep, If) && !VN_IS(nodep, Case)) {
            nodep->foreach(f);
            return;
        }
        selectorOf(nodep)->foreach(f);
        const AstCase* const casep = VN_CAST(nodep, Case);
        for (const AstCaseItem* itemp = casep ? casep->itemsp() : nullptr; itemp;
             itemp = VN_AS(itemp->nextp(), CaseItem)) {
            if (itemp->condsp()) itemp->condsp()->foreachAndNext(f);
        }
    }
    //! Call a function with each list of statements in a statement, as far as it runs, until one
    //! is accepted
    bool anyBranch(AstNode* nodep, const std::function<bool(AstNode*)>& f) const {
        const int taken = takenOf(nodep);
        const std::vector<AstNode*> stmtps = branchesOf(nodep);
        if (taken >= 0) return f(stmtps[taken]);
        for (AstNode* const stmtsp : stmtps) {
            if (f(stmtsp)) return true;
        }
        if (AstLoop* const loopp = VN_CAST(nodep, Loop)) return f(loopp->stmtsp());
        if (AstJumpBlock* const blockp = VN_CAST(nodep, JumpBlock)) return f(blockp->stmtsp());
        return false;
    }
};

//######################################################################
// Tell the tests of an edge from other uses of a clock
//
// `clk'event and clk = '1'` is the test of an edge, and so is a condition on the level of clk
// under one that only tests its event. What the level is compared with there is the value the
// event gave the signal, which no register samples.

class EdgeTests final {
    // STATE
    const std::vector<EventTest>& m_tests;  // Tests of the process
    std::set<const EventTest*> m_plainps;  // Tests of an event that is no edge

    // METHODS
    static bool reads(const AstNode* nodep, const AstVar* varp) {
        return nodep && nodep->existsAndNext([varp](const AstVarRef* refp) {
            return refp->varp() == varp;
        });
    }
    static void addTerms(AstNodeExpr* exprp, std::vector<AstNodeExpr*>& termps) {
        if (VN_IS(exprp, And) || VN_IS(exprp, LogAnd)) {
            addTerms(VN_AS(exprp, NodeBiop)->lhsp(), termps);
            addTerms(VN_AS(exprp, NodeBiop)->rhsp(), termps);
        } else {
            termps.push_back(exprp);
        }
    }
    static void useLevel(AstNodeExpr* exprp, const EventTest& test) {
        std::vector<AstNodeExpr*> readps;
        exprp->foreach([&](AstNodeExpr* nodep) {
            if (nodep->sameTree(test.signalp)) readps.push_back(nodep);
        });
        for (AstNodeExpr* const readp : readps) {
            AstVarRef* const levelp = new AstVarRef{readp->fileline(), test.levelp, VAccess::READ};
            readp->replaceWith(levelp);
            VL_DO_DANGLING(readp->deleteTree(), readp);
        }
    }
    static bool isTerm(const std::vector<AstNodeExpr*>& termps, const AstVar* varp) {
        return std::any_of(termps.begin(), termps.end(), [varp](const AstNodeExpr* termp) {
            const AstVarRef* const refp = VN_CAST(termp, VarRef);
            return refp && refp->varp() == varp;
        });
    }
    //! Handle an expression, and add the tests of an event it does not combine with a level
    void expression(AstNodeExpr* exprp, std::set<const EventTest*>& eventps) {
        std::vector<AstNodeExpr*> termps;
        addTerms(exprp, termps);
        for (const EventTest& test : m_tests) {
            if (!isTerm(termps, test.eventp)) continue;
            useLevel(exprp, test);
            if (!reads(exprp, test.levelp)) eventps.insert(&test);
        }
        termps.clear();
        addTerms(exprp, termps);
        for (AstNodeExpr* const termp : termps) children(termp, eventps);
    }
    void children(AstNode* nodep, std::set<const EventTest*>& eventps) {
        for (AstNode* childp : {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
            for (; childp; childp = childp->nextp()) {
                if (AstNodeExpr* const exprp = VN_CAST(childp, NodeExpr)) {
                    expression(exprp, eventps);
                }
            }
        }
    }
    void statements(AstNode* nodep, const std::set<const EventTest*>& outerps) {
        for (; nodep; nodep = nodep->nextp()) {
            std::set<const EventTest*> eventps;
            if (AstIf* const ifp = VN_CAST(nodep, If)) {
                for (const EventTest* const testp : outerps) useLevel(ifp->condp(), *testp);
                expression(ifp->condp(), eventps);
                std::vector<AstNodeExpr*> termps;
                addTerms(ifp->condp(), termps);
                std::set<const EventTest*> innerps;
                for (const EventTest* const testp : outerps) {
                    if (!reads(ifp->condp(), testp->levelp)) innerps.insert(testp);
                }
                for (const EventTest* const testp : eventps) {
                    if (isTerm(termps, testp->eventp)) innerps.insert(testp);
                }
                statements(ifp->thensp(), innerps);
                statements(ifp->elsesp(), outerps);
                for (const EventTest* const testp : eventps) {
                    if (!reads(ifp->thensp(), testp->levelp)) m_plainps.insert(testp);
                }
                continue;
            }
            children(nodep, eventps);
            m_plainps.insert(eventps.begin(), eventps.end());
            if (AstCase* const casep = VN_CAST(nodep, Case)) {
                for (AstCaseItem* itemp = casep->itemsp(); itemp;
                     itemp = VN_AS(itemp->nextp(), CaseItem)) {
                    statements(itemp->stmtsp(), outerps);
                }
            } else if (AstLoop* const loopp = VN_CAST(nodep, Loop)) {
                statements(loopp->stmtsp(), outerps);
            } else if (AstJumpBlock* const blockp = VN_CAST(nodep, JumpBlock)) {
                statements(blockp->stmtsp(), outerps);
            }
        }
    }

public:
    // CONSTRUCTORS
    EdgeTests(const std::vector<EventTest>& tests, AstNode* stmtsp)
        : m_tests{tests} {
        if (!tests.empty()) statements(stmtsp, {});
    }
    ~EdgeTests() = default;

    // ACCESSORS
    bool allEdges() const { return m_plainps.empty(); }
};

//######################################################################
// Find what an edge changes
//
// A statement that a run without an event also gets to may still depend on the edge, as in
// `if rst = '1' or rising_edge(clk) then`. So this compares two runs that start from the same
// values, one on an edge of a clock and one without any event: an assignment is changed by the
// edge if only the first run gets to it, or if it assigns another value there, or if only the
// second run gets to a later one that replaces it.
//
// The runs are followed side by side. Everything they compute gets a number, so two values are
// the same if their numbers are. The number of a condition is that of its binary decision
// diagram, so it does not matter how it is written: `rst = '1' or false` is `rst = '1'`. That of
// another value stands for the expression and the numbers of the variables in it.
//
// A variable that keeps its value between runs is a register of its own. What follows from it is
// logic, which an edge does not change by itself.

class EdgeFlow final {
public:
    //! Called for each assignment that an edge changes: the test and the level after the edge.
    //! The test is null for one that only runs if several signals have an event at once.
    using Found = std::function<void(AstNodeAssign*, const EventTest*, bool)>;

private:
    // TYPES
    using Numbers = std::vector<int>;  // One of each run
    //! What the runs know of a variable that the body assigns
    struct Values final {
        Numbers numbers;
        Numbers lives;  // Where paths meet: condition for getting there on one that changed it
    };
    using Flow = VhdlFlow<const AstVar*, Values>;
    struct Meeting final {
        Flow::Meeting paths;
        Numbers lives;  // Condition for getting there
    };
    struct Edge final {
        const EventTest* testp;
        int level;  // Of the signal after it, -1 if it is no bit
    };
    //! A loop or a jump block around the current statement
    struct Exit final {
        const AstNode* nodep;
        Meeting meeting;  // Of the paths to what follows
        int jumps;  // m_jumps before it
        bool crossed = false;  // A jump goes on to an outer one
        std::vector<bool> differs;  // Edges that decide when it ends
    };
    //! What was found about a loop, when it was followed
    struct LoopEdges final {
        // Edges that change each variable
        std::map<const AstVar*, std::vector<bool>, AstVarLess> changed;
        std::vector<bool> ends;  // Edges that decide when it ends
    };
    //! A condition that is not constant is a choice by its first unknown bit
    struct Decision final {
        int bit;
        int zero;  // The condition if it is 0
        int one;  // The condition if it is 1
    };

    // CONSTANTS
    static constexpr int NEVER = 0;  // Numbers of the constant conditions
    static constexpr int ALWAYS = 1;
    static constexpr int CHOICE = -1;  // Kinds of values that are no expression
    static constexpr int EQUAL = -2;

    // STATE
    const std::vector<EventTest>& m_tests;
    const std::unordered_set<const AstVar*>& m_storedps;  // Variables whose value outlives a run
    const Found m_found;
    // Each edge has two runs, without an event at that level of the clock and with the edge.
    // Nothing is known of the events in one more run, the last.
    std::vector<Edge> m_edges;
    // Combine no conditions beyond this number of them, which grows with the process
    std::size_t m_maxDecisions = 1 << 16;
    std::vector<Decision> m_decisions{{INT_MAX, NEVER, NEVER}, {INT_MAX, ALWAYS, ALWAYS}};
    std::map<std::array<int, 3>, int> m_unique;  // Decision -> its index
    std::map<std::array<int, 3>, int> m_chosen;  // Arguments of choose() -> its result
    std::map<std::pair<int, Numbers>, int> m_numbers;  // Kind of value and its parts -> number
    std::map<int, int> m_bits;  // Number of a one-bit value -> the unknown bit for it
    std::unordered_map<uint32_t, std::vector<const AstNode*>> m_nodeps;  // Expressions by hash
    std::unordered_map<const AstNode*, int> m_kinds;  // Equal expressions have the same
    std::map<std::pair<const AstNode*, const AstVar*>, int> m_places;  // Kinds of new values
    int m_lastKind = 0;
    Flow m_flow;
    Numbers m_lives;  // Condition for getting to the current statement
    bool m_live = true;  // Some run may get here
    bool m_reporting = true;  // Not on a first pass through a loop
    std::vector<Exit> m_exits;
    std::unordered_map<const AstLoop*, LoopEdges> m_loops;
    int m_jumps = 0;  // Number of jumps so far, apart from those within a statement before
    // Assignments to each variable or signal so far, and the condition for each
    std::unordered_map<const AstVar*, std::vector<std::pair<AstNodeAssign*, Numbers>>> m_earlier;
    std::vector<AstNodeAssign*> m_togetherps;  // Assignments that the last run gets to
    std::unordered_set<const AstNode*> m_reachedps;  // Those that another run gets to

    // METHODS
    int runs() const { return static_cast<int>(m_edges.size()) * 2 + 1; }
    //! Call a function for each run, and collect the results
    Numbers ofRuns(const std::function<int(int)>& f) const {
        Numbers result;
        result.reserve(runs());
        for (int run = 0; run < runs(); ++run) result.push_back(f(run));
        return result;
    }

    // Conditions
    int decision(int bit, int zero, int one) {
        if (zero == one) return zero;
        const auto pair
            = m_unique.emplace(std::array<int, 3>{{bit, zero, one}}, m_decisions.size());
        if (pair.second) m_decisions.push_back({bit, zero, one});
        return pair.first->second;
    }
    int number(int kind, const Numbers& parts) {
        return m_numbers.emplace(std::make_pair(kind, parts), m_numbers.size()).first->second;
    }
    //! The condition that a one-bit value holds, of which only its number is known
    int unknown(int kind, const Numbers& parts) {
        const int bit
            = m_bits.emplace(number(kind, parts), static_cast<int>(m_bits.size())).first->second;
        return decision(bit, NEVER, ALWAYS);
    }
    int choose(int condition, int one, int zero) {
        if (condition == ALWAYS || one == zero) return one;
        if (condition == NEVER) return zero;
        if (one == ALWAYS && zero == NEVER) return condition;
        const std::array<int, 3> key{{condition, one, zero}};
        const auto it = m_chosen.find(key);
        if (it != m_chosen.end()) return it->second;
        int result = 0;
        if (m_decisions.size() > m_maxDecisions) {
            result = unknown(CHOICE, {condition, one, zero});
        } else {
            const int bit = std::min(
                {m_decisions[condition].bit, m_decisions[one].bit, m_decisions[zero].bit});
            const auto half = [&](int from, bool value) {
                const Decision& fromDecision = m_decisions[from];
                if (fromDecision.bit != bit) return from;
                return value ? fromDecision.one : fromDecision.zero;
            };
            const int low = choose(half(condition, false), half(one, false), half(zero, false));
            const int high = choose(half(condition, true), half(one, true), half(zero, true));
            result = decision(bit, low, high);
        }
        return m_chosen[key] = result;
    }
    int both(int a, int b) { return choose(a, b, NEVER); }
    int either(int a, int b) { return choose(a, ALWAYS, b); }
    int opposite(int a) { return choose(a, NEVER, ALWAYS); }
    int equal(int a, int b) { return choose(a, b, opposite(b)); }

    // Values
    int kindOf(AstNode* nodep) {
        int& result = m_kinds[nodep];
        if (result) return result;
        if (nodep->isPure()) {  // Else it may have another value each time
            std::vector<const AstNode*>& nodeps = m_nodeps[V3Hasher::uncachedHash(nodep).value()];
            for (const AstNode* const otherp : nodeps) {
                if (otherp->sameTree(nodep)) return result = m_kinds.at(otherp);
            }
            nodeps.push_back(nodep);
        }
        return result = ++m_lastKind;
    }
    //! The kind of the value that a variable gets at some point
    int placeOf(const AstNode* nodep, const AstVar* varp) {
        int& result = m_places[{nodep, varp}];
        if (!result) result = ++m_lastKind;
        return result;
    }
    //! What a run knows of a stand-in of a test, -1 if nothing
    int known(const AstVar* varp, int run) const {
        if (run == runs() - 1) return -1;
        const Edge& edge = m_edges[run / 2];
        if (varp == edge.testp->levelp) return edge.level;
        for (const EventTest& test : m_tests) {
            if (varp == test.eventp) return &test == edge.testp && run % 2 == 1;
        }
        return -1;
    }
    //! What decides the value of an expression apart from signals
    Numbers partsOf(const AstNode* nodep, int run) {
        Numbers parts;
        nodep->foreach([&](const AstVarRef* refp) {
            const Numbers& numbers = m_flow[refp->varp()].numbers;
            parts.push_back(numbers.empty() ? known(refp->varp(), run) : numbers[run]);
        });
        return parts;
    }
    int condition(AstNodeExpr* exprp, int run) {
        if (VN_IS(exprp, Const) || VN_IS(exprp, VarRef)) {
            if (AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
                const Numbers& numbers = m_flow[refp->varp()].numbers;
                if (refp->width() == 1 && !numbers.empty()) return numbers[run];
            }
            const int value
                = constantCondition(exprp, [&](const AstVar* varp) { return known(varp, run); });
            if (value >= 0) return value ? ALWAYS : NEVER;
        } else if (VN_IS(exprp, LogNot) || (VN_IS(exprp, Not) && exprp->width() == 1)) {
            return opposite(condition(VN_AS(exprp, NodeUniop)->lhsp(), run));
        } else if (AstCond* const condp = VN_CAST(exprp, Cond)) {
            return choose(condition(condp->condp(), run), condition(condp->thenp(), run),
                          condition(condp->elsep(), run));
        } else if (AstNodeBiop* const biopp = VN_CAST(exprp, NodeBiop)) {
            const bool bits = biopp->lhsp()->width() == 1 && biopp->rhsp()->width() == 1;
            const bool isAnd = VN_IS(exprp, LogAnd) || (bits && VN_IS(exprp, And));
            const bool isOr = VN_IS(exprp, LogOr) || (bits && VN_IS(exprp, Or));
            const bool isEq = bits && (VN_IS(exprp, Eq) || VN_IS(exprp, EqCase));
            const bool isNeq
                = bits && (VN_IS(exprp, Neq) || VN_IS(exprp, NeqCase) || VN_IS(exprp, Xor));
            if (isAnd || isOr || isEq || isNeq) {
                const int lhs = condition(biopp->lhsp(), run);
                const int rhs = condition(biopp->rhsp(), run);
                return isAnd  ? both(lhs, rhs)
                       : isOr ? either(lhs, rhs)
                       : isEq ? equal(lhs, rhs)
                              : opposite(equal(lhs, rhs));
            }
        }
        // The level of the clock, where it is not a part of the test
        if (run < runs() - 1 && m_edges[run / 2].level >= 0
            && exprp->sameTree(m_edges[run / 2].testp->signalp)) {
            return m_edges[run / 2].level;
        }
        return unknown(kindOf(exprp), partsOf(exprp, run));
    }
    //! The number of a value. That of one bit is a condition.
    int value(AstNodeExpr* exprp, int run) {
        if (exprp->width() == 1) return condition(exprp, run);
        if (AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
            const Numbers& numbers = m_flow[refp->varp()].numbers;
            if (!numbers.empty()) return numbers[run];
        } else if (AstCond* const condp = VN_CAST(exprp, Cond)) {
            return chooseValue(false, condition(condp->condp(), run), value(condp->thenp(), run),
                               value(condp->elsep(), run));
        }
        return number(kindOf(exprp), partsOf(exprp, run));
    }
    int chooseValue(bool bit, int condition, int one, int zero) {
        if (bit) return choose(condition, one, zero);
        if (condition == ALWAYS || one == zero) return one;
        return condition == NEVER ? zero : number(CHOICE, {condition, one, zero});
    }
    int newValue(const AstNode* nodep, const AstVar* varp, const Numbers& parts) {
        const int kind = placeOf(nodep, varp);
        return varp->width() == 1 ? unknown(kind, parts) : number(kind, parts);
    }
    static bool allSame(const Numbers& numbers) {
        return std::count(numbers.begin(), numbers.end(), numbers[0])
               == static_cast<std::ptrdiff_t>(numbers.size());
    }
    //! The values that a variable has after this statement, which gives it these
    Numbers valuesAfter(const AstNode* nodep, const AstVar* varp, Numbers numbers) {
        if (m_storedps.count(varp) && !allSame(numbers)) {
            const int same = newValue(nodep, varp, {});
            numbers.assign(numbers.size(), same);
        }
        return numbers;
    }
    void setValue(const AstNode* nodep, const AstVar* varp, const Numbers& numbers) {
        m_flow.change(varp).numbers = valuesAfter(nodep, varp, numbers);
    }
    bool differ(const Numbers& numbers, std::size_t edge) const {
        return numbers[edge * 2] != numbers[edge * 2 + 1];
    }

    // Paths
    void updateLive() {
        m_live = std::any_of(m_lives.begin(), m_lives.end(),
                             [](int condition) { return condition != NEVER; });
    }
    //! Another path to what follows this statement gives a variable these numbers
    void join(const AstNode* nodep, const AstVar* varp, Values& joined, const Numbers& numbers,
              const Numbers& lives) {
        if (joined.numbers != numbers) {
            const bool bit = varp->width() == 1;
            joined.numbers = valuesAfter(nodep, varp, ofRuns([&](int run) {
                                             if (joined.lives[run] == NEVER) return numbers[run];
                                             return chooseValue(bit, lives[run], numbers[run],
                                                                joined.numbers[run]);
                                         }));
        }
        joined.lives = ofRuns([&](int run) { return either(joined.lives[run], lives[run]); });
    }
    //! The current path gets to what follows this statement
    void meet(const AstNode* nodep, Meeting& meeting) {
        if (!meeting.paths.reached()) meeting.lives.assign(runs(), NEVER);
        m_flow.meet(meeting.paths,
                    [&](const AstVar* varp, Values& joined, const Values& values, bool first) {
                        if (first) joined = {values.numbers, Numbers(runs(), NEVER)};
                        join(nodep, varp, joined, values.numbers, m_lives);
                    });
        meeting.lives = ofRuns([&](int run) { return either(meeting.lives[run], m_lives[run]); });
    }
    //! Continue where these paths meet
    void finish(const AstNode* nodep, Meeting meeting) {
        m_live = meeting.paths.reached();
        m_flow.finish(std::move(meeting.paths),
                      [&](const AstVar* varp, Values& joined, const Values& values, bool) {
                          join(nodep, varp, joined, values.numbers, ofRuns([&](int run) {
                                   return both(meeting.lives[run], opposite(joined.lives[run]));
                               }));
                      });
        if (m_live) m_lives = std::move(meeting.lives);
    }
    //! Continue after a loop or jump block, which every path to it reaches unless a jump leads
    //! further
    void finishExit(const Numbers& before) {
        Exit exit = std::move(m_exits.back());
        m_exits.pop_back();
        finish(exit.nodep, std::move(exit.meeting));
        if (exit.crossed) return;
        m_lives = before;
        m_jumps = exit.jumps;
    }
    //! Follow lists of statements, each if its condition holds
    void branches(const AstNode* nodep, const std::vector<std::pair<Numbers, AstNode*>>& arms) {
        const Numbers before = m_lives;
        const int jumps = m_jumps;
        Meeting meeting{m_flow.start(), {}};
        for (const auto& arm : arms) {
            m_lives = ofRuns([&](int run) { return both(before[run], arm.first[run]); });
            updateLive();
            statements(arm.second);
            if (m_live) meet(nodep, meeting);
            m_flow.rewind(meeting.paths);
        }
        finish(nodep, std::move(meeting));
        if (!m_live || jumps == m_jumps) m_lives = before;
    }
    void caseBranches(AstCase* casep) {
        std::vector<std::pair<Numbers, AstNode*>> arms;
        const Numbers selector = ofRuns([&](int run) { return value(casep->exprp(), run); });
        const bool bit = casep->exprp()->width() == 1;
        Numbers rest(runs(), ALWAYS);  // No earlier choice
        AstNode* othersp = nullptr;
        for (AstCaseItem* itemp = casep->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), CaseItem)) {
            // The choices cover every value of the selector (IEEE 1076-2008 10.9)
            if (itemp->isDefault() || (!itemp->nextp() && !othersp)) {
                othersp = itemp->stmtsp();
                if (itemp->nextp()) continue;
                break;
            }
            Numbers taken(runs(), NEVER);
            for (AstNode* choicep = itemp->condsp(); choicep; choicep = choicep->nextp()) {
                for (int run = 0; run < runs(); ++run) {
                    const int choice = value(VN_AS(choicep, NodeExpr), run);
                    const int match = choice == selector[run] ? ALWAYS
                                      : bit ? equal(choice, selector[run])
                                            : unknown(EQUAL, {selector[run], choice});
                    taken[run] = either(taken[run], match);
                }
            }
            for (int run = 0; run < runs(); ++run) {
                taken[run] = both(taken[run], rest[run]);
                rest[run] = both(rest[run], opposite(taken[run]));
            }
            arms.emplace_back(taken, itemp->stmtsp());
        }
        arms.emplace_back(rest, othersp);
        branches(casep, arms);
    }
    //! Follow any iteration of a loop, which finds the variables as an earlier one left them
    void loop(AstLoop* loopp) {
        const Numbers before = m_lives;
        const bool reporting = m_reporting;
        // An outer loop may have followed this one before, and found some
        auto& changed = m_loops[loopp].changed;
        std::vector<bool>& ends = m_loops[loopp].ends;
        ends.resize(m_edges.size());
        loopp->foreach([&](const AstVarRef* refp) {
            if (refp->access().isReadOnly()) return;
            const Numbers& numbers = m_flow[refp->varp()].numbers;
            if (numbers.empty()) return;
            std::vector<bool>& edges = changed[refp->varp()];
            edges.resize(m_edges.size());
            for (std::size_t i = 0; i < edges.size(); ++i) {
                if (differ(numbers, i)) edges[i] = true;
            }
        });
        const auto partsFor = [&](const std::vector<bool>& edges, int run) {
            return run < runs() - 1 && edges[run / 2] ? Numbers{run % 2} : Numbers{};
        };
        for (bool settled = false;;) {
            m_reporting = settled && reporting;
            m_lives = before;
            m_exits.push_back({loopp, {m_flow.start(), {}}, m_jumps, false, ends});
            for (const auto& entry : changed) {
                m_flow.change(entry.first).numbers = ofRuns([&](int run) {
                    return newValue(loopp, entry.first, partsFor(entry.second, run));
                });
            }
            for (int run = 0; run < runs() - 1; ++run) {
                if (!ends[run / 2]) continue;
                m_lives[run] = both(m_lives[run], unknown(placeOf(loopp, nullptr), {run % 2}));
            }
            statements(loopp->stmtsp());
            bool again = false;
            for (auto& entry : changed) {
                for (std::size_t i = 0; m_live && i < m_edges.size(); ++i) {
                    if (entry.second[i] || !differ(m_flow[entry.first].numbers, i)) continue;
                    entry.second[i] = again = true;
                }
            }
            for (std::size_t i = 0; i < m_edges.size(); ++i) {
                if (ends[i] || !m_exits.back().differs[i] || differ(before, i)) continue;
                ends[i] = again = true;
            }
            if (!again && settled == reporting) break;
            settled = !again;
            m_live = true;
            m_flow.cancel(m_exits.back().meeting.paths);
            m_exits.pop_back();
        }
        finishExit(before);
        m_reporting = reporting;
    }
    //! The current paths may end this loop
    void noteEnd(Exit& exit) const {
        for (std::size_t i = 0; i < m_edges.size(); ++i) {
            if (differ(m_lives, i)) exit.differs[i] = true;
        }
    }

    // Statements
    //! An earlier assignment takes effect on an edge if that keeps the run from replacing it
    void noteKept(AstNodeAssign* assignp) {
        AstVarRef* const refp = VN_CAST(assignp->lhsp()->baseFromp(true), VarRef);
        if (!refp) return;
        bool exact = false;
        const VIntervalSet<uint64_t> bits = refBits(refp, exact);
        auto& earlier = m_earlier[refp->varp()];
        for (std::size_t i = 0; i < m_edges.size(); ++i) {
            const int off = m_lives[i * 2];
            const int kept = both(off, opposite(m_lives[i * 2 + 1]));
            if (kept == NEVER) continue;
            for (const auto& entry : earlier) {
                AstVarRef* const otherp = VN_AS(entry.first->lhsp()->baseFromp(true), VarRef);
                if (refBits(otherp, exact).minus(bits) == refBits(otherp, exact)) continue;
                if (both(entry.second[i * 2 + 1], kept) == NEVER) continue;
                m_found(entry.first, m_edges[i].testp, m_edges[i].level != 0);
            }
        }
        earlier.emplace_back(assignp, m_lives);
    }
    void assign(AstNodeAssign* assignp) {
        const Numbers values = ofRuns([&](int run) { return value(assignp->rhsp(), run); });
        const std::vector<Numbers> targets = [&]() {
            std::vector<Numbers> parts;
            for (int run = 0; run < runs(); ++run) parts.push_back(partsOf(assignp->lhsp(), run));
            return parts;
        }();
        if (m_reporting) {
            const bool bit = assignp->rhsp()->width() == 1;
            for (std::size_t i = 0; i < m_edges.size(); ++i) {
                const int off = i * 2;
                const int on = off + 1;
                const int reached = m_lives[on];
                const int other = targets[off] != targets[on] ? ALWAYS
                                  : bit ? opposite(equal(values[off], values[on]))
                                  : values[off] != values[on] ? ALWAYS
                                                              : NEVER;
                if (both(reached, either(other, opposite(m_lives[off]))) != NEVER) {
                    m_found(assignp, m_edges[i].testp, m_edges[i].level != 0);
                }
            }
            noteKept(assignp);
            if (m_lives.back() != NEVER) m_togetherps.push_back(assignp);
            if (std::any_of(m_lives.begin(), m_lives.end() - 1,
                            [](int condition) { return condition != NEVER; })) {
                m_reachedps.insert(assignp);
            }
        }
        std::vector<std::pair<const AstVar*, Numbers>> after;
        assignp->lhsp()->foreach([&](const AstVarRef* refp) {
            const AstVar* const varp = refp->varp();
            if (refp->access().isReadOnly() || !m_flow.has(varp)) return;
            after.emplace_back(varp, assignp->lhsp() == refp ? values : ofRuns([&](int run) {
                                   Numbers parts = targets[run];
                                   parts.push_back(values[run]);
                                   return newValue(assignp, varp, parts);
                               }));
        });
        for (const auto& entry : after) setValue(assignp, entry.first, entry.second);
    }
    void statement(AstNode* nodep) {
        if (AstNodeAssign* const assignp = VN_CAST(nodep, NodeAssign)) {
            assign(assignp);
        } else if (AstIf* const ifp = VN_CAST(nodep, If)) {
            const Numbers taken = ofRuns([&](int run) { return condition(ifp->condp(), run); });
            const Numbers skipped = ofRuns([&](int run) { return opposite(taken[run]); });
            branches(ifp, {{taken, ifp->thensp()}, {skipped, ifp->elsesp()}});
        } else if (AstCase* const casep = VN_CAST(nodep, Case)) {
            if (casep->itemsp()) caseBranches(casep);
        } else if (AstLoop* const loopp = VN_CAST(nodep, Loop)) {
            loop(loopp);
        } else if (AstLoopTest* const testp = VN_CAST(nodep, LoopTest)) {
            Exit& exit = *std::find_if(m_exits.rbegin(), m_exits.rend(),
                                       [](const Exit& outer) { return VN_IS(outer.nodep, Loop); });
            const Numbers before = m_lives;
            const Numbers goes = ofRuns([&](int run) { return condition(testp->condp(), run); });
            const auto go = [&](bool on) {
                m_lives = ofRuns([&](int run) {
                    return both(before[run], on ? goes[run] : opposite(goes[run]));
                });
                updateLive();
            };
            go(false);
            if (m_live) meet(exit.nodep, exit.meeting);
            ++m_jumps;
            noteEnd(exit);
            go(true);
        } else if (AstJumpBlock* const blockp = VN_CAST(nodep, JumpBlock)) {
            const Numbers before = m_lives;
            m_exits.push_back({blockp,
                               {m_flow.start(), {}},
                               m_jumps,
                               false,
                               std::vector<bool>(m_edges.size(), false)});
            statements(blockp->stmtsp());
            if (m_live) meet(blockp, m_exits.back().meeting);
            finishExit(before);
        } else if (const AstJumpGo* const gop = VN_CAST(nodep, JumpGo)) {
            ++m_jumps;
            for (auto it = m_exits.rbegin(); it != m_exits.rend(); ++it) {
                if (it->nodep == gop->blockp()) {
                    meet(it->nodep, it->meeting);
                    break;
                }
                it->crossed = true;
                noteEnd(*it);
            }
            m_live = false;
        } else {
            // Nothing is known of what it assigns
            std::vector<std::pair<const AstVar*, Numbers>> after;
            nodep->foreach([&](const AstVarRef* refp) {
                const AstVar* const varp = refp->varp();
                if (refp->access().isReadOnly() || !m_flow.has(varp)) return;
                after.emplace_back(varp, ofRuns([&](int run) {
                                       return newValue(nodep, varp, partsOf(nodep, run));
                                   }));
            });
            for (const auto& entry : after) setValue(nodep, entry.first, entry.second);
        }
    }
    void statements(AstNode* stmtsp) {
        for (; stmtsp && m_live; stmtsp = stmtsp->nextp()) statement(stmtsp);
    }

public:
    // CONSTRUCTORS
    EdgeFlow(const std::vector<EventTest>& tests, AstNode* stmtsp,
             const std::unordered_set<const AstVar*>& storedps, const Found& found)
        : m_tests{tests}
        , m_storedps{storedps}
        , m_found{found} {
        for (const EventTest& test : tests) {
            if (test.signalp->width() == 1) {
                m_edges.push_back({&test, 1});
                m_edges.push_back({&test, 0});
            } else {
                m_edges.push_back({&test, -1});
            }
        }
        m_lives.assign(runs(), ALWAYS);
        std::unordered_set<const AstVar*> signalps;
        stmtsp->foreachAndNext([&](const AstAssignDly* assignp) {
            assignp->lhsp()->foreach(
                [&](const AstVarRef* refp) { signalps.insert(refp->varp()); });
        });
        stmtsp->foreachAndNext([&](const AstVarRef* refp) {
            m_maxDecisions += 8;
            const AstVar* const varp = refp->varp();
            if (refp->access().isReadOnly() || signalps.count(varp)) return;
            if (m_flow.has(varp)) return;
            m_flow.change(varp).numbers.assign(runs(), newValue(nullptr, varp, {}));
        });
        statements(stmtsp);
        for (AstNodeAssign* const assignp : m_togetherps) {
            if (!m_reachedps.count(assignp)) m_found(assignp, nullptr, false);
        }
    }
    ~EdgeFlow() = default;
    VL_UNCOPYABLE(EdgeFlow);
};

}  // namespace

//######################################################################
// Processes
//
// Everything that VHDL defines as a process is lowered to an Activation: its statements, the
// signals whose events resume it, and the signals whose events it tests. The tests refer to
// stand-in variables. ActivationEmitter then looks at what the statements do in a run without any
// event of a tested signal, called an off run below. That tells what the process is, for the code
// that is emitted as well as for the audit:
//
// - Without a test, it is logic that follows all it reads. The sensitivity is completed.
// - With the test of one clock and an off run without effect, all it does is under an edge of
//   that clock, and it runs on that edge only.
// - An off run may instead choose between constants, ahead of the clocked statements, as
//   `if rst = '1' then q <= '0'; elsif rising_edge(clk)` does. Such a choice is an asynchronous
//   control. The process also runs when the condition of a choice with an effect becomes true,
//   and then does not get to the clocked statements.
// - Any other process runs on each event of what an off run reads and of the clocks, and
//   compares the clocks with their previous values.
//
// The first run, at time zero, is an off run. An event of the start signal causes it, where it
// may have an effect.

void Lowering::Activation::deleteTree() {
    if (firstp) firstp->deleteTree();
    if (bodyp) bodyp->deleteTree();
    firstp = bodyp = nullptr;
    for (AstNodeExpr* const signalp : signalps) signalp->deleteTree();
    signalps.clear();
    for (const EventTest& test : tests) test.deleteTree();
    tests.clear();
}

void EventTest::deleteTree() const {
    signalp->deleteTree();
    eventp->deleteTree();
    levelp->deleteTree();
}

void Lowering::lowerProcess(const Process& process) {
    VL_RESTORER(m_inProcess);
    m_inProcess = true;
    forgetValues();
    // The process declarative part declares variables that hide module-level names
    LocalPart part{*this};
    emitProcessDecls(part, process);
    TimedStmts timed;
    if (process.hasSensitivity) findTimedStmts(process.body, timed);
    if (timed.delays) {
        auditNote(process.flp, V3ErrorCode::VHDLUNCHECKED,
                  "Synthesis ignores the delay of an assignment");
    }
    if (!process.hasSensitivity || timed.delays
        || (process.concurrent && (timed.waits || timed.bareWait))) {
        lowerWaitProcess(process);
        return;
    }
    Activation activation;
    activation.flp = process.flp;
    activation.all = process.sensitivityAll;
    activation.concurrent = process.concurrent;
    {
        VL_RESTORER(m_eventTestsp);
        m_eventTestsp = &activation.tests;
        activation.bodyp = lowerStmtList(process.body);
    }
    if (!lowerSensitivity(process, activation.signalps)) {
        activation.deleteTree();
        return;
    }
    emitActivation(activation);
}

bool Lowering::lowerSensitivity(const Process& process, std::vector<AstNodeExpr*>& signalps) {
    if (process.concurrent) {
        addStatementSignals(*process.body[0], signalps);
        return true;
    }
    for (const ExprP& namep : process.sensitivityNames) {
        if (isPartAlias(*namep)) {
            AstNodeExpr* const signalp = lowerSignalName(*namep);
            if (!signalp) return false;
            signalps.push_back(signalp);
            continue;
        }
        AstVar* const varp = lookupVar(*namep);
        if (!varp) {
            namep->flp->v3error("VHDL: '" + namep->spelling
                                + "' in a sensitivity list is not a signal.");
            return false;
        }
        // A variable is not a signal, so it never becomes a sensitivity item
        if (m_variables.count(varp)) continue;
        signalps.push_back(new AstVarRef{process.flp, varp, VAccess::READ});
    }
    // An element designator denotes a subelement signal: the process runs when that element
    // changes, so the element expression is its sensitivity item
    for (const ExprP& elemp : process.sensitivityElems) {
        const Expr* namep = elemp.get();
        while (namep && namep->kind != Expr::NAME) namep = namep->a.get();
        if (namep && m_variables.count(lookupVar(*namep))) {
            namep->flp->v3error("VHDL: '" + namep->spelling
                                + "' in a sensitivity list is not a signal.");
            return false;
        }
        AstNodeExpr* const signalp = elemp->kind == Expr::ATTR ? lowerExpr(*elemp, nullptr)
                                                               : lowerDesignator(*elemp, false);
        if (!signalp) return false;
        signalps.push_back(signalp);
    }
    return true;
}

bool Lowering::eventTest(const Expr& name, EventTest& test) {
    if (!m_eventTestsp) {
        unsupportedError(name.flp, "event of a signal outside of a process");
        return false;
    }
    AstNodeExpr* const signalp = lowerDesignator(name, false);
    if (!signalp) return false;
    if (findEventTest(signalp, test)) return true;
    unsupportedError(name.flp, "event of anything but a static signal name");
    return false;
}

//! Find or add the test of the signal, which is taken. False if the name is not static.
bool Lowering::findEventTest(AstNodeExpr* signalp, EventTest& test) {
    AstVarRef* const refp = VN_CAST(signalp->baseFromp(true), VarRef);
    int lsb = 0;
    int width = 0;
    if (!refp || m_variables.count(refp->varp()) || refp->varp()->isParam()
        || !selectedBits(refp, lsb, width)) {
        signalp->deleteTree();
        return false;
    }
    for (const EventTest& known : *m_eventTestsp) {
        if (!known.signalp->sameTree(signalp)) continue;
        signalp->deleteTree();
        test = known;
        return true;
    }
    FileLine* const flp = signalp->fileline();
    const std::string suffix = std::to_string(++m_edgeSeq) + "__" + refp->varp()->name();
    test.signalp = signalp;
    test.eventp = new AstVar{flp, VVarType::VAR, "__Vevent_" + suffix,
                             findBasic(flp, VBasicDTypeKwd::LOGIC)};
    test.levelp = new AstVar{flp, VVarType::VAR, "__Vlevel_" + suffix, signalp->dtypep()};
    m_eventTestsp->push_back(test);
    return true;
}

//! Give the stand-ins of a test their values. Takes the expressions.
void Lowering::resolveTest(const EventTest& test, AstNode* nodesp, AstNodeExpr* eventp,
                           AstNodeExpr* levelp) {
    std::vector<AstVarRef*> refps;
    if (nodesp) {
        nodesp->foreachAndNext([&](AstVarRef* refp) {
            if (refp->varp() == test.eventp || refp->varp() == test.levelp) refps.push_back(refp);
        });
    }
    for (AstVarRef* const refp : refps) {
        AstNodeExpr* const valuep = refp->varp() == test.eventp ? eventp : levelp;
        refp->replaceWith(valuep->cloneTree(false));
        VL_DO_DANGLING(refp->deleteTree(), refp);
    }
    resolveChecks(test, nodesp, eventp, levelp);
    eventp->deleteTree();
    levelp->deleteTree();
}

//! Whether a condition may hold in a run without any of the tested events
bool Lowering::holdsWithoutEvent(const AstNodeExpr* condp, const EventTests& tests) {
    KnownValues known;
    for (const EventTest& test : tests) known.emplace(test.eventp, false);
    return constantCondition(condp, known) != 0;
}

//! If a wait condition only holds on an event of the one signal it tests, the item for that,
//! and the condition for when it resumed the wait. Else null, with nothing changed. `checksp` are
//! the marks of its checks.
AstSenItem* Lowering::takeEdge(EventTests& tests, AstNodeExpr*& condp, AstNodeStmt* checksp) {
    const EventTest test = tests[0];
    FileLine* const flp = condp->fileline();
    if (test.signalp->width() != 1 || holdsWithoutEvent(condp, tests)) return nullptr;
    AstIf* const holderp = new AstIf{flp, condp};
    const EdgeTests edges{tests, holderp};
    const auto holds = [&](bool level) {
        return constantCondition(holderp->condp(), {{test.eventp, true}, {test.levelp, level}})
               != 0;
    };
    const bool rising = holds(true);
    const bool falling = holds(false);
    const bool edge = rising != falling;
    for (AstNode* const nodep : {static_cast<AstNode*>(holderp), static_cast<AstNode*>(checksp)}) {
        resolveTest(test, nodep, bitConst(flp, '1'),
                    edge ? bitConst(flp, rising ? '1' : '0') : test.signalp->cloneTree(false));
    }
    condp = holderp->condp()->unlinkFrBack();
    holderp->deleteTree();
    AstSenItem* const itemp = new AstSenItem{flp,
                                             !edge    ? VEdgeType::ET_BOTHEDGE
                                             : rising ? VEdgeType::ET_POSEDGE
                                                      : VEdgeType::ET_NEGEDGE,
                                             test.signalp->cloneTree(false)};
    test.deleteTree();
    tests.clear();
    return itemp;
}

//! The signals that a process(all) with timing controls reads
std::vector<AstNodeExpr*> Lowering::bodySignals(AstNodeStmt* bodyp, const EventTests& tests) {
    // The body only assigns its own temporaries immediately, besides variables
    std::unordered_set<const AstVar*> seen;
    bodyp->foreachAndNext([&](AstAssign* assignp) {
        assignp->lhsp()->foreach([&](AstVarRef* refp) {
            if (refp->access().isWriteOrRW()) seen.insert(refp->varp());
        });
    });
    // The time of a delayed assignment starts nothing
    std::unordered_set<const AstVarRef*> timeps;
    bodyp->foreachAndNext([&](AstAssignDly* assignp) {
        if (!assignp->timingControlp()) return;
        assignp->timingControlp()->foreach([&](AstVarRef* refp) { timeps.insert(refp); });
    });
    std::vector<AstNodeExpr*> signalps;
    for (const EventTest& test : tests) {
        seen.insert(test.eventp);
        seen.insert(test.levelp);
        signalps.push_back(test.signalp->cloneTree(false));
    }
    bodyp->foreachAndNext([&](AstVarRef* refp) {
        if (!refp->access().isReadOrRW() || m_variables.count(refp->varp())) return;
        if (timeps.count(refp)) return;
        if (seen.insert(refp->varp()).second) signalps.push_back(refp->cloneTree(false));
    });
    return signalps;
}

//! Refer to a signal that is 0 while the design is initialized and 1 from then on. What is
//! sensitive to it runs once, before time passes, along with what the events of the initial blocks
//! resume.
static AstVarRef* newStartRef(AstNetlist* rootp, Design& design, FileLine* flp) {
    AstPackage* const packagep = rootp->dollarUnitPkgp();
    AstVar*& startp = design.startVarp;
    if (!startp) {
        FileLine* const quietFlp = new FileLine{flp};  // It is only in sensitivity lists
        quietFlp->modifyWarnOff(V3ErrorCode::UNUSEDSIGNAL, true);
        startp = new AstVar{quietFlp, VVarType::VAR, "__Vstart",
                            rootp->typeTablep()->findBasicDType(flp, VBasicDTypeKwd::BIT)};
        const auto newAssign = [&](bool value) {
            AstVarRef* const lhsp = new AstVarRef{flp, startp, VAccess::WRITE};
            lhsp->classOrPackagep(packagep);
            return new AstAssign{flp, lhsp, new AstConst{flp, AstConst::BitTrue{}, value}};
        };
        packagep->addStmtsp(startp);
        packagep->addStmtsp(new AstInitialStatic{flp, newAssign(false)});
        packagep->addStmtsp(new AstInitial{flp, newAssign(true)});
    }
    AstVarRef* const refp = new AstVarRef{flp, startp, VAccess::READ};
    refp->classOrPackagep(packagep);
    return refp;
}

//! Bits that a list of signal names denotes, as far as their indexes are static
static VarBits selectedBits(const std::vector<AstNodeExpr*>& signalps) {
    VarBits result;
    for (AstNodeExpr* const signalp : signalps) {
        signalp->foreach([&](AstVarRef* refp) {
            bool exact = false;
            const VIntervalSet<uint64_t> bits = refBits(refp, exact);
            if (exact) result[refp->varp()].add(bits);
        });
    }
    return result;
}

//! Add the variable of a reference if it reads other bits than the listed ones
class MissingSignals final {
    VarBits m_listed;  // What the list names
    std::vector<AstVar*> m_varps;  // Once each, in the order of the reads
    std::unordered_set<const AstVar*> m_seenps;  // The same

public:
    explicit MissingSignals(const VarBits& listed)
        : m_listed{listed} {}
    void add(AstVarRef* refp) {
        AstVar* const varp = refp->varp();
        if (m_seenps.count(varp)) return;
        bool exact = false;
        if (refBits(refp, exact).minus(m_listed[varp]).empty()) return;
        m_seenps.insert(varp);
        m_varps.push_back(varp);
    }
    const std::vector<AstVar*>& varps() const { return m_varps; }
};

struct Lowering::ActivationEmitter final {
    // STATE
    Lowering& m_lower;  // The unit being lowered
    Activation& m_act;  // The process
    FileLine* const m_flp;  // Its source location
    KnownValues m_off;  // No tested signal has an event
    std::unique_ptr<const BodyVisitor> m_offp;  // The off runs
    std::unordered_set<const AstVar*> m_storedps;  // Variables whose value outlives a run
    std::unordered_set<const AstVar*> m_ownps;  // Stand-ins, and what the process assigns at once
    AstSenItem* m_itemsp = nullptr;  // Sensitivity of the block to emit
    std::unordered_map<uint32_t, std::vector<AstSenItem*>> m_itemps;  // The same by expression
    // What the audit is told about the process
    Design::ProcessInfo m_info{Design::ProcessInfo::LOGIC, {}, {}, {}, {}, {}, false};

    // METHODS
    ActivationEmitter(Lowering& lowering, Activation& activation)
        : m_lower{lowering}
        , m_act{activation}
        , m_flp{activation.flp} {}

    bool isVariable(const AstVar* varp) const {
        return m_lower.m_variables.count(varp) || m_ownps.count(varp);
    }
    void addItem(VEdgeType type, AstNodeExpr* exprp) {
        std::vector<AstSenItem*>& itemps = m_itemps[V3Hasher::uncachedHash(exprp).value()];
        for (AstSenItem* const itemp : itemps) {
            if (itemp->edgeType() == type && itemp->sensp()->sameTree(exprp)) {
                exprp->deleteTree();
                return;
            }
        }
        itemps.push_back(new AstSenItem{m_flp, type, exprp});
        m_itemsp = AstNode::addNextNull(m_itemsp, itemps.back());
    }
    void addChanged(const std::vector<AstNodeExpr*>& signalps) {
        for (AstNodeExpr* const signalp : signalps) {
            addItem(VEdgeType::ET_CHANGED, signalp->cloneTree(false));
        }
    }
    AstVarRef* start() const { return newStartRef(m_lower.m_rootp, *m_lower.m_designp, m_flp); }
    void addStart() { addItem(VEdgeType::ET_CHANGED, start()); }
    AstNodeExpr* newLogic(AstNodeExpr* exprp) const {
        exprp->dtypep(m_lower.findBasic(m_flp, VBasicDTypeKwd::LOGIC));
        return exprp;
    }
    AstVarRef* read(AstVar* varp) const { return new AstVarRef{m_flp, varp, VAccess::READ}; }
    AstNodeStmt* assign(AstVar* varp, AstNodeExpr* valuep) const {
        return new AstAssign{m_flp, new AstVarRef{m_flp, varp, VAccess::WRITE}, valuep};
    }
    //! Add a flag that is 0 at first
    AstVar* newFlag(const std::string& prefix) {
        return m_lower.newFlag(m_flp, prefix + std::to_string(++m_lower.m_edgeSeq));
    }
    //! Assign at the end of the delta
    AstNodeStmt* assignLater(AstVar* varp, AstNodeExpr* valuep) const {
        return new AstAssignDly{m_flp, new AstVarRef{m_flp, varp, VAccess::WRITE}, valuep};
    }
    AstNodeExpr* one() const { return m_lower.bitConst(m_flp, '1'); }

    AstNodeExpr* levelOf(const EventTest& test, int level) const {
        return level < 0 ? test.signalp->cloneTree(false)
                         : m_lower.bitConst(m_flp, level ? '1' : '0');
    }
    //! Leave out what never runs, which may be all of the statements
    static AstNodeStmt* reduce(AstNodeStmt* stmtsp) {
        AstInitial* const holderp = new AstInitial{stmtsp->fileline(), stmtsp};
        BodyVisitor{stmtsp, true}.removeDead(holderp->stmtsp());
        AstNode* const restp
            = holderp->stmtsp() ? holderp->stmtsp()->unlinkFrBackWithNext() : nullptr;
        holderp->deleteTree();
        return VN_CAST(restp, NodeStmt);
    }
    //! Drop the tests that no statement refers to any more
    void removeUnusedTests() {
        std::unordered_set<const AstVar*> usedps;
        for (AstNodeStmt* const stmtsp : {m_act.firstp, m_act.bodyp}) {
            if (!stmtsp) continue;
            stmtsp->foreachAndNext([&](const AstVarRef* refp) { usedps.insert(refp->varp()); });
        }
        EventTests tests;
        for (const EventTest& test : m_act.tests) {
            if (usedps.count(test.eventp) || usedps.count(test.levelp)) {
                tests.push_back(test);
            } else {
                for (AstNodeStmt* const stmtsp : {m_act.firstp, m_act.bodyp}) {
                    m_lower.resolveTest(test, stmtsp, m_lower.bitConst(m_flp, '0'),
                                        m_lower.bitConst(m_flp, '0'));
                }
                test.deleteTree();
            }
        }
        m_act.tests = std::move(tests);
    }

    //! What a process reads and drives in these runs, apart from its own variables
    void addUses(const BodyVisitor& runs, std::vector<Design::SignalUse>& reads,
                 std::vector<Design::SignalUse>& writes) const {
        const auto neededps = runs.neededStmts(m_act.bodyp, m_storedps);
        runs.foreachLive(m_act.bodyp, neededps, [&](AstNode* nodep) {
            AstVarRef* const refp = VN_CAST(nodep, VarRef);
            if (!refp || refp->varp()->isParam()) return;
            if (&runs == m_offp.get() && runs.isKept(refp)) return;
            AstVar* const varp = refp->varp();
            if (isVariable(varp) && !m_lower.m_designp->sharedVariables.count(varp)) return;
            int lsb = 0;
            int width = 0;
            selectedBits(refp, lsb, width);
            if (refp->access().isReadOrRW()) reads.push_back({varp, lsb, width});
            if (refp->access().isWriteOrRW()) writes.push_back({varp, lsb, width});
        });
    }

    bool testsEvent(const AstNode* nodep, bool list) const {
        const auto isTest = [&](const AstVarRef* refp) { return m_off.count(refp->varp()) != 0; };
        return nodep && (list ? nodep->existsAndNext(isTest) : nodep->exists(isTest));
    }

    //! Add what an off run reads to the sensitivity. A synthesized process follows that,
    //! whatever its sensitivity list names. False after a diagnostic.
    bool completeSensitivity() {
        if (!m_act.bodyp) return true;
        VarBits listed = selectedBits(m_act.signalps);
        for (const EventTest& test : m_act.tests) {
            AstVarRef* const refp = VN_AS(test.signalp->baseFromp(true), VarRef);
            bool exact = false;
            if (!m_act.all && !refBits(refp, exact).minus(listed[refp->varp()]).empty()) {
                unsupportedError(
                    m_flp, m_act.waits ? "'event after a wait that is not sensitive to the signal"
                                       : "clock edge on a signal outside the sensitivity list");
                return false;
            }
        }
        // A process resumes on what its wait names, and on nothing else
        if (m_act.waits) return true;
        MissingSignals missing{listed};
        std::unordered_set<const AstVar*> readps;  // Not only to keep their value
        std::vector<AstNodeExpr*> externalps;  // Names in another design unit
        const auto neededps = m_offp->neededStmts(m_act.bodyp, m_storedps);
        m_offp->foreachLive(m_act.bodyp, neededps, [&](AstNode* nodep) {
            AstVarRef* const refp = VN_CAST(nodep, VarRef);
            if (!refp) {
                externalps.push_back(VN_AS(nodep, NodeExpr));
                return;
            }
            AstVar* const varp = refp->varp();
            if (!refp->access().isReadOrRW() || isVariable(varp) || varp->isParam()) return;
            // What an attribute keeps of a signal is reported as such, and a constant never
            // changes
            if (!m_act.all
                && (VString::startsWith(varp->name(), "__Vhist_")
                    || m_lower.m_designp->startConstps.count(varp))) {
                return;
            }
            // With another driver, a signal that is assigned to itself follows that
            if (!m_offp->isKept(refp)) {
                readps.insert(varp);
            } else if (m_lower.m_designp->unresolvedSignals.count(varp)) {
                return;
            }
            missing.add(refp);
        });
        if (!m_act.all && !drives()) return true;
        std::vector<AstVar*> missingps = missing.varps();
        for (AstVar* const varp : missingps) m_act.signalps.push_back(read(varp));
        for (AstNodeExpr* const externalp : externalps) {
            m_act.signalps.push_back(externalp->cloneTree(false));
        }
        if (m_act.all) return true;
        if (!externalps.empty() && !m_act.concurrent) {
            m_lower.auditNote(m_flp, V3ErrorCode::VHDLSENS,
                              "Process reads an object of another design unit that its"
                              " sensitivity list does not name; simulated as if listed, as"
                              " synthesis does");
        }
        missingps.erase(std::remove_if(missingps.begin(), missingps.end(),
                                       [&](const AstVar* varp) { return !readps.count(varp); }),
                        missingps.end());
        if (!missingps.empty()) m_lower.noteMissing(m_flp, missingps, m_act.concurrent);
        return true;
    }
    //! Whether an off run may change what the process drives. One that only reports is a test
    //! bench, and no logic that follows its inputs.
    bool drives() const {
        const bool reports = BodyVisitor{m_act.bodyp}.signalps().empty();
        const std::unordered_set<const AstVar*>& sharedps = m_lower.m_designp->sharedVariables;
        const auto& variableps = m_offp->variableps();
        return !m_offp->signalps().empty()
               || std::any_of(variableps.begin(), variableps.end(), [&](const AstVar* varp) {
                      return (reports ? sharedps : m_storedps).count(varp) != 0;
                  });
    }

    //! The condition for a run on an event of the asynchronous controls. False if an off run is
    //! no choice between constants ahead of the clocked statements, which are in `clockedp`.
    bool findControls(std::vector<AstNodeExpr*>& controlps, AstNode*& clockedp) const {
        AstNodeExpr* noneBeforep = nullptr;  // No earlier choice is taken
        AstNode* stmtsp = m_act.bodyp;
        bool ok = true;
        while (ok && m_offp->anyEffect(stmtsp, m_storedps)) {
            AstIf* const ifp = findChoice(stmtsp);
            ok = ifp && isControl(ifp->condp()) && !testsEvent(ifp->thensp(), true);
            if (!ok) break;
            const auto both = [&](AstNodeExpr* condp) {
                if (!noneBeforep) return condp;
                return newLogic(new AstAnd{m_flp, noneBeforep->cloneTree(false), condp});
            };
            if (m_offp->anyEffect(ifp->thensp(), m_storedps)) {
                ok = isConstant(ifp->thensp());
                controlps.push_back(both(ifp->condp()->cloneTree(false)));
            }
            AstNodeExpr* const laterp
                = both(newLogic(new AstNot{m_flp, ifp->condp()->cloneTree(false)}));
            if (noneBeforep) noneBeforep->deleteTree();
            noneBeforep = laterp;
            stmtsp = ifp->elsesp();
        }
        if (noneBeforep) noneBeforep->deleteTree();
        clockedp = stmtsp;
        return ok;
    }
    //! The only statement that has an effect or a test of an event, null if it is no `if`
    AstIf* findChoice(AstNode* stmtsp) const {
        AstIf* foundp = nullptr;
        for (; stmtsp; stmtsp = stmtsp->nextp()) {
            if (!m_offp->hasEffect(stmtsp, m_storedps) && !testsEvent(stmtsp, false)) continue;
            if (foundp || !VN_IS(stmtsp, If)) return nullptr;
            foundp = VN_AS(stmtsp, If);
        }
        return foundp;
    }
    //! Whether a condition only depends on signals, other than a clock
    bool isControl(AstNodeExpr* condp) const {
        std::vector<AstNodeExpr*> clockps;
        for (const EventTest& test : m_act.tests) clockps.push_back(test.signalp);
        VarBits clocks = selectedBits(clockps);
        bool ok = condp->isPure()
                  && !condp->exists([](const AstNode* nodep) { return isExternalName(nodep); });
        condp->foreach([&](AstVarRef* refp) {
            bool exact = false;
            const VIntervalSet<uint64_t> bits = refBits(refp, exact);
            if (isVariable(refp->varp()) || !(bits.minus(clocks[refp->varp()]) == bits))
                ok = false;
        });
        return ok;
    }
    static bool isConstant(AstNodeStmt* stmtsp) {
        const BodyVisitor body{stmtsp, true};
        const auto& early = body.early();
        return body.isPure() && std::all_of(early.begin(), early.end(), [](const auto& entry) {
                   return entry.second.empty() || entry.first->isParam();
               });
    }

    //! Emit a process that runs on the edges of one clock and on asynchronous controls, false if
    //! it is none
    bool emitRegister() {
        if (m_act.tests.size() != 1) return false;
        const EventTest test = m_act.tests[0];
        std::vector<AstNodeExpr*> controlps;
        AstNode* clockedp = nullptr;
        if (test.signalp->width() != 1 || !findControls(controlps, clockedp)
            || (m_act.waits && !controlps.empty()) || m_act.firstp) {
            for (AstNodeExpr* const controlp : controlps) controlp->deleteTree();
            return false;
        }
        const auto onEdge = [&](bool level) {
            const KnownValues known{{test.eventp, true}, {test.levelp, level}};
            return clockedp
                   && BodyVisitor{m_act.bodyp, true, known, nullptr, m_offp.get()}.anyEffect(
                       clockedp, m_storedps);
        };
        const bool rising = onEdge(true);
        const bool falling = onEdge(false);
        if (rising || falling) {
            addItem(rising && falling ? VEdgeType::ET_BOTHEDGE
                    : rising          ? VEdgeType::ET_POSEDGE
                                      : VEdgeType::ET_NEGEDGE,
                    test.signalp->cloneTree(false));
        }
        for (AstNodeExpr* const controlp : controlps) {
            // One that is active from the start has no edge
            m_itemsp = AstNode::addNextNull(
                m_itemsp, V3FirstChange::newResetMark(m_flp, controlp->cloneTree(false)));
            addItem(VEdgeType::ET_POSEDGE, controlp);
        }
        const int level = rising && falling ? -1 : rising ? 1 : 0;
        m_lower.resolveTest(test, m_act.bodyp, m_lower.bitConst(m_flp, '1'), levelOf(test, level));
        AstNodeStmt* const bodyp = m_act.bodyp ? reduce(m_act.bodyp) : nullptr;
        m_act.bodyp = nullptr;
        emitBlock(bodyp);
        return true;
    }
    //! Emit a process that finds out itself which signals have an event
    void emitGeneral() {
        // An edge takes the values that are there, but the rest follows its inputs
        if (!m_act.waits) {
            m_lower.settleChecks(m_act.bodyp,
                                 [&](const AstNode* markp) { return m_offp->runs(markp); });
        }
        addChanged(m_act.signalps);
        for (const EventTest& test : m_act.tests) {
            addItem(VEdgeType::ET_CHANGED, test.signalp->cloneTree(false));
        }
        AstNodeStmt* savesp = nullptr;  // Keep the present values for the next run
        AstNodeStmt* eventsp = nullptr;  // Compare with those of the run before
        AstNodeExpr* anyp = nullptr;  // Whether any signal has an event
        AstVar* const ranp = m_act.waits && !m_act.firstp ? nullptr : newFlag("__Vran_");
        for (const EventTest& test : m_act.tests) {
            const std::string suffix = test.eventp->name().substr(std::strlen("__Vevent_"));
            AstVar* const prevp
                = m_lower.newProcessVar(m_flp, "__Vprev_" + suffix, test.signalp->dtypep());
            AstVar* const eventp
                = m_lower.newProcessVar(m_flp, test.eventp->name(), test.eventp->dtypep());
            savesp = AstNode::addNextNull(savesp, assign(prevp, test.signalp->cloneTree(false)));
            AstNodeExpr* changedp
                = m_lower.makeChanged(m_flp, test.signalp->cloneTree(false), read(prevp));
            // The first run without a wait has no event, so it is an off run
            if (!m_act.waits) changedp = newLogic(new AstAnd{m_flp, read(ranp), changedp});
            eventsp = AstNode::addNextNull(eventsp, assign(eventp, changedp));
            anyp = anyp ? newLogic(new AstOr{m_flp, anyp, read(eventp)}) : read(eventp);
            m_lower.resolveTest(test, m_act.bodyp, read(eventp), levelOf(test, -1));
        }
        AstNodeStmt* bodyp = savesp;
        if (m_act.waits) {
            // The values that the signals have before any process runs
            m_lower.m_modp->addStmtsp(new AstInitialStatic{m_flp, savesp->cloneTree(true)});
        } else {
            bodyp = AstNode::addNext(bodyp, assign(ranp, one()));
        }
        bodyp = AstNode::addNext(bodyp, m_act.bodyp);
        m_act.bodyp = nullptr;
        if (m_act.firstp) {
            // What a wait names may have an event in the very delta of the first run. In VHDL that
            // run comes before, so the process resumes in the next delta, which still sees it.
            AstVar* const againp = newFlag("__Vagain_");
            addItem(VEdgeType::ET_CHANGED, read(againp));
            AstNodeStmt* const firstp
                = AstNode::addNext(AstNode::addNext(m_act.firstp, assignLater(ranp, one())),
                                   assignLater(againp, anyp->cloneTree(false)));
            m_act.firstp = nullptr;
            bodyp = new AstIf{m_flp, read(ranp), bodyp, firstp};
        }
        anyp->deleteTree();
        if (ranp) addStart();
        emitBlock(AstNode::addNext(eventsp, bodyp));
    }
    void emitLogic() {
        // Without an event to test, nothing happens after a wait
        AstNodeStmt*& stmtsp = m_act.waits ? m_act.firstp : m_act.bodyp;
        if (!m_act.waits) {
            m_lower.settleChecks(stmtsp);
            addChanged(m_act.signalps);
        }
        addStart();
        AstNodeStmt* const bodyp = stmtsp;
        stmtsp = nullptr;
        emitBlock(bodyp);
    }
    void emitBlock(AstNodeStmt* bodyp) {
        if (!bodyp || !m_itemsp) {
            if (bodyp) bodyp->deleteTree();
            if (m_itemsp) m_itemsp->deleteTree();
            return;
        }
        AstAlways* const alwaysp
            = new AstAlways{m_flp, VAlwaysKwd::ALWAYS, new AstSenTree{m_flp, m_itemsp}, bodyp};
        m_lower.m_modp->addStmtsp(alwaysp);
        m_lower.m_designp->processes.emplace(alwaysp, std::move(m_info));
    }

    //! Report what the audit cannot see in the block
    void note() const {
        const auto readsSignal = [&](AstNodeStmt* stmtsp) {
            return stmtsp && stmtsp->existsAndNext([&](const AstVarRef* refp) {
                return refp->access().isReadOrRW() && !isVariable(refp->varp())
                       && !refp->varp()->isParam();
            });
        };
        if (!m_act.bodyp) {
            if (readsSignal(m_act.firstp)) {
                m_lower.auditNote(m_flp, V3ErrorCode::VHDLUNCHECKED,
                                  "Process runs once, and does not follow what it reads");
            }
            return;
        }
        if (m_act.tests.empty()) return;
        const BodyVisitor& off = *m_offp;
        if (off.isPure() && !off.isRepeatable()) {
            m_lower.auditNote(
                m_flp, V3ErrorCode::VHDLAUDIT,
                "Process changes a variable it keeps outside of a clock edge; change it"
                " at the edge only");
        }
        off.anyLiveAssign(m_act.bodyp, [&](AstNodeAssign* assignp) {
            const AstVarRef* const refp = VN_CAST(assignp->lhsp()->baseFromp(true), VarRef);
            const bool kept
                = VN_IS(assignp, AssignDly) || (refp && m_storedps.count(refp->varp()));
            if (!refp || !kept || off.assigns(refp->varp()) || isHold(assignp)
                || !off.isDerived(assignp)) {
                return false;
            }
            m_lower.auditNote(
                assignp->fileline(), V3ErrorCode::VHDLAUDIT,
                (VN_IS(assignp, AssignDly) ? "Signal " : "Variable ") + sourceName(refp->varp())
                    + " takes the value of other signals outside of a clock edge, but"
                      " not on every path, which infers a latch; assign it on every path, or at"
                      " the edge only");
            return true;
        });
    }

    //! Report what an edge changes as no register does, which has one clock, uses one edge of it,
    //! and keeps its value until the next one. `edges` tells that all tests are those of an edge.
    void noteEdges(bool edges) const {
        //! Bits that an edge changes
        struct Write final {
            const EventTest* testp;
            bool level;
            VIntervalSet<uint64_t> bits;
            bool exact;  // An index does not select these bits at run time
        };
        std::map<const AstVar*, std::vector<Write>> writes;
        std::set<const AstVar*> reportedps;
        std::set<const AstVar*> replacedps;  // Reported as not keeping their value
        // A copy may give a signal its own value back
        std::unordered_set<const AstVar*> copiedps;
        m_act.bodyp->foreachAndNext([&](const AstAssign* assignp) {
            assignp->rhsp()->foreach(
                [&](const AstVarRef* refp) { copiedps.insert(refp->varp()); });
        });
        // Without a list this is a test bench, as synthesis takes a wait for one edge only
        const V3ErrorCode code = m_act.waits ? V3ErrorCode::VHDLUNCHECKED : V3ErrorCode::VHDLAUDIT;
        const auto nameOf = [](const EventTest& test) {
            return sourceName(VN_AS(test.signalp->baseFromp(true), VarRef)->varp());
        };
        const auto whatFor = [&](const Write& write, const std::vector<Write>& others) {
            const std::string name = nameOf(*write.testp);
            for (const Write& other : others) {
                if (other.testp == write.testp && other.level == write.level) continue;
                if (other.bits.minus(write.bits) == other.bits) continue;
                if (other.testp == write.testp) {
                    return " changes on both edges of clock " + name
                           + ", which no register does; use one register for each edge";
                }
                // A memory may have a port for each clock
                if (!other.exact && !write.exact) continue;
                return " changes on edges of clocks " + nameOf(*other.testp) + " and " + name
                       + ", which no register does; use one clock and synchronize the other"
                         " signal to it";
            }
            return std::string{};
        };
        EdgeFlow{m_act.tests, m_act.bodyp, m_storedps,
                 [&](AstNodeAssign* assignp, const EventTest* testp, bool level) {
                     AstVarRef* const refp = VN_CAST(assignp->lhsp()->baseFromp(true), VarRef);
                     if (refp && VString::startsWith(refp->varp()->name(), "__Vloop_")) return;
                     // Of a variable that starts from another value in each run, only what never
                     // happens on one edge is of interest
                     const bool kept
                         = VN_IS(assignp, AssignDly) || (refp && m_storedps.count(refp->varp()))
                           || (refp && !testp && m_lower.m_variables.count(refp->varp()));
                     // A hold on an edge may take the place of what the logic gives the signal
                     const bool hold = VN_IS(assignp, AssignDly) && isHold(assignp);
                     if (!refp || !kept) return;
                     AstVar* const varp = refp->varp();
                     if (testp && VN_IS(assignp, AssignDly) && m_offp->assigns(varp)
                         && !copiedps.count(varp) && !replacedps.count(varp)
                         && m_lower.auditNote(
                             assignp->fileline(), V3ErrorCode::VHDLAUDIT,
                             "Signal " + sourceName(varp)
                                 + " does not keep the value that a clock edge gives it, as a"
                                   " register does; use a signal for the register and another"
                                   " one for the logic")) {
                         replacedps.insert(varp);
                     }
                     if (!edges || hold) return;
                     std::string what = " only changes if several signals have an event in the"
                                        " same delta cycle, which no register does; use one clock"
                                        " and an enable";
                     if (testp) {
                         Write write{testp, level, {}, false};
                         write.bits = refBits(refp, write.exact);
                         std::vector<Write>& others = writes[varp];
                         what = whatFor(write, others);
                         others.push_back(write);
                     }
                     if (!what.empty() && !reportedps.count(varp)
                         && m_lower.auditNote(assignp->fileline(), code,
                                              (VN_IS(assignp, AssignDly) ? "Signal " : "Variable ")
                                                  + sourceName(varp) + what)) {
                         reportedps.insert(varp);
                     }
                 }};
    }

    //! Keep the assignments of signals to themselves, to look at once all drivers are known
    void recordHolds() const {
        if (!m_act.bodyp) return;
        m_act.bodyp->foreachAndNext([&](const AstAssignDly* assignp) {
            if (!isHold(assignp)) return;
            AstVarRef* const refp = VN_AS(assignp->lhsp()->baseFromp(true), VarRef);
            bool exact = false;
            m_lower.m_designp->holds.push_back({refp->varp(), refBits(refp, exact),
                                                assignp->fileline(),
                                                !m_act.waits && m_offp->runs(assignp)});
        });
    }

    void emit() {
        m_lower.markChecks(m_act.firstp);
        m_lower.markChecks(m_act.bodyp);
        const EdgeTests edges{m_act.tests, m_act.bodyp};
        if (m_act.firstp) {
            // No signal has an event at time zero
            for (const EventTest& test : m_act.tests) {
                m_lower.resolveTest(test, m_act.firstp, m_lower.bitConst(m_flp, '0'),
                                    levelOf(test, -1));
            }
            m_act.firstp = reduce(m_act.firstp);
        }
        removeUnusedTests();
        if (!edges.allEdges()) {
            m_lower.auditNote(
                m_flp, m_act.waits ? V3ErrorCode::VHDLUNCHECKED : V3ErrorCode::VHDLAUDIT,
                "Process tests an event that is no clock edge; use rising_edge or falling_edge of"
                " one signal, or do not test for events");
        }
        for (const EventTest& test : m_act.tests) {
            m_off.emplace(test.eventp, false);
            m_ownps.insert(test.eventp);
            m_ownps.insert(test.levelp);
        }
        if (m_act.bodyp) {
            m_act.bodyp->foreachAndNext([&](const AstAssign* assignp) {
                assignp->lhsp()->foreach([&](const AstVarRef* refp) {
                    if (refp->access().isWriteOrRW()) m_ownps.insert(refp->varp());
                });
            });
            const std::unordered_set<const AstVar*>& sharedps = m_lower.m_designp->sharedVariables;
            m_storedps.insert(sharedps.begin(), sharedps.end());
            const BodyVisitor body{m_act.bodyp};
            for (const auto& entry : body.early()) {
                if (body.variableps().count(entry.first)) m_storedps.insert(entry.first);
            }
        }
        // Only the messages about a process with an edge ask what derives from signals
        BodyVisitor::IsVariable isOwn;
        if (!m_act.tests.empty()) {
            isOwn = [this](const AstVar* varp) { return isVariable(varp); };
        }
        m_offp.reset(new BodyVisitor{m_act.bodyp, true, m_off, isOwn});
        if (!completeSensitivity()) {
            m_act.deleteTree();
            return;
        }
        note();
        recordHolds();
        if (m_act.bodyp && !m_act.tests.empty()) noteEdges(edges.allEdges());
        if (m_act.tests.empty()) {
            if (m_act.waits) m_info.kind = Design::ProcessInfo::OTHER;
            m_info.continuous = m_act.concurrent && m_offp->isFollowed() && !m_offp->latchp();
            emitLogic();
        } else {
            m_info.kind = m_act.waits && !edges.allEdges() ? Design::ProcessInfo::OTHER
                                                           : Design::ProcessInfo::REGISTER;
            for (const EventTest& test : m_act.tests) {
                AstVarRef* const refp = VN_AS(test.signalp->baseFromp(true), VarRef);
                int lsb = 0;
                int width = 0;
                selectedBits(refp, lsb, width);
                m_info.clocks.push_back({refp->varp(), lsb, width});
            }
            addUses(BodyVisitor{m_act.bodyp, true, {}, nullptr, m_offp.get()}, m_info.reads,
                    m_info.writes);
            if (m_offp->anyEffect(m_act.bodyp, m_storedps)) {
                addUses(*m_offp, m_info.asyncReads, m_info.asyncWrites);
            }
            if (!emitRegister()) emitGeneral();
        }
        m_act.deleteTree();
    }
};

void Lowering::emitActivation(Activation& activation) {
    ActivationEmitter{*this, activation}.emit();
}

//! Report the signals that a process or concurrent statement reads without being sensitive to
void Lowering::noteMissing(FileLine* flp, const std::vector<AstVar*>& missingps, bool concurrent) {
    std::string names;
    for (const AstVar* const varp : missingps) {
        names += (names.empty() ? "" : ", ") + sourceName(varp);
    }
    auditNote(flp, V3ErrorCode::VHDLSENS,
              concurrent ? "Concurrent statement reads " + names
                               + " only inside a subprogram, so VHDL does not run it when that"
                                 " changes; simulated as if it did, as synthesis does"
                         : "Process reads " + names
                               + ", missing from its sensitivity list; simulated as if listed, as"
                                 " synthesis does");
}

//! Emit a concurrent assignment without an event as a continuous one. `signalps` are the
//! signals it is sensitive to, which are deleted.
void Lowering::emitWire(FileLine* flp, AstNodeStmt* stmtsp,
                        const std::vector<AstNodeExpr*>& signalps, bool association) {
    markChecks(stmtsp);
    settleChecks(stmtsp);
    const VarBits listed = selectedBits(signalps);
    for (AstNodeExpr* const signalp : signalps) signalp->deleteTree();
    std::unordered_set<const AstVar*> ownps;
    stmtsp->foreachAndNext([&](const AstAssign* assignp) {
        assignp->lhsp()->foreach([&](const AstVarRef* refp) {
            if (refp->access().isWriteOrRW()) ownps.insert(refp->varp());
        });
    });
    MissingSignals missing{listed};
    stmtsp->foreachAndNext([&](AstVarRef* refp) {
        AstVar* const varp = refp->varp();
        if (!refp->access().isReadOrRW() || varp->isParam() || ownps.count(varp)
            || m_variables.count(varp)) {
            return;
        }
        missing.add(refp);
    });
    if (!missing.varps().empty()) noteMissing(flp, missing.varps(), true);
    if (association) {
        emitAssociation(flp, stmtsp);
    } else {
        m_modp->addStmtsp(new AstAlways{flp, VAlwaysKwd::CONT_ASSIGN, nullptr, stmtsp});
    }
}

//! Emit what connects a port to its actual, such as a conversion. It takes no delta in VHDL.
void Lowering::emitAssociation(FileLine* flp, AstNodeStmt* stmtsp) {
    AstAlways* const alwaysp = new AstAlways{flp, VAlwaysKwd::CONT_ASSIGN, nullptr, stmtsp};
    m_modp->addStmtsp(alwaysp);
    m_designp->processes.emplace(
        alwaysp, Design::ProcessInfo{Design::ProcessInfo::ASSOCIATION, {}, {}, {}, {}, {}, true});
}

ScopeSave Lowering::saveScope() {
    ScopeSave saved;
    saved.objects = m_objects.snapshot();
    saved.types = m_types.snapshot();
    saved.subprograms = m_subprograms.snapshot();
    return saved;
}

void Lowering::restoreScope(const ScopeSave& saved) {
    m_objects = saved.objects;
    m_types = saved.types;
    m_subprograms = saved.subprograms;
}

//! Declare the types, constants and variables of a process declarative part
void Lowering::emitProcessDecls(LocalPart& part, const Process& process) {
    registerSubprograms(process.subprograms, -1, part.index());
    part.declared();
    const auto emitDecl = [&](const Decl& decl) {
        if (decl.kind == Decl::CONSTANT) {
            emitModuleConstant(decl, "__Vprc_");
            return;
        }
        VType type;
        if (!resolveType(decl.type, type)) return;
        if (rejectUnmodelledObject(type, decl.flp)) return;
        for (const DeclaredName& name : decl.names) {
            // Mangle so the same variable name in two processes stays distinct
            const std::string mangled = "__Vvar_" + std::to_string(++m_varSeq) + "__" + name.first;
            AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, mangled, type.dtp};
            traceDeclared(varp);
            m_modp->addStmtsp(varp);
            declareObject(name.declp, Object{varp, type});
            m_variables.insert(varp);
            if (decl.kind == Decl::FILE) {
                // `open mode is name` opens the file when the process starts
                if (decl.init) {
                    if (AstNodeStmt* const openp
                        = makeFileOpen(decl.flp, varp, *decl.init, decl.fileMode.get())) {
                        addInitial(m_modp, decl.flp, openp, varp);
                    }
                }
                continue;
            }
            emitInitialValue(m_modp, varp, type, decl.init.get());
        }
    };
    elaborateInOrder(process, emitDecl, [&part]() { part.declared(); });
}

//######################################################################
// Delayed signal assignments
//
// A driver keeps its pending transactions in a queue (IEEE 1076-2008 14.7.2), as only their
// times and values tell which of them a later assignment deletes. Each transaction has a fork
// that waits for its time and then drives the signal with what is due.

//! Let the copies of a target evaluate the calls in its indexes once
void Lowering::shareIndexes(Expr& target) const {
    const auto share = [&](const ExprP& indexp) {
        if (!indexp || !hasToRun(*indexp)) return;
        Expr* exprp = indexp.get();
        while (exprp->kind == Expr::PAREN) exprp = exprp->a.get();
        exprp->shared = true;
    };
    const bool aggregate = target.kind == Expr::AGG_POSITIONAL || target.kind == Expr::AGG_NAMED;
    for (const ExprP& argp : target.args) {
        if (aggregate) {
            shareIndexes(*argp);
        } else {
            share(argp);
        }
    }
    share(target.b);
    share(target.c);
    if (target.a) shareIndexes(*target.a);
}

//! Lower an assignment with a delay. Each AstAssignDly it becomes has the number of femtoseconds
//! as its delay, for lowerDrivers.
AstNodeStmt* Lowering::lowerDelayedAssign(const Stmt& stmt) {
    if (!m_seqWait) stmt.flp->v3fatalSrc("findTimedStmts missed a delayed assignment");
    const DelayClause& delays = stmt.delays;
    // The waveform elements share one target, which is evaluated once (IEEE 1076-2008 10.5.2.2)
    VL_RESTORER_CLEAR(m_shared);
    const ExprP targetp = cloneExpr(*stmt.target);
    shareIndexes(*targetp);
    const auto newAssign = [&](const Expr& value) {
        StmtP assignp = std::make_unique<Stmt>(Stmt::ASSIGN);
        assignp->flp = stmt.flp;
        assignp->target = cloneExpr(*targetp);
        assignp->value = cloneExpr(value);
        return assignp;
    };
    const Waveform& waveform = delays.waveforms[0];
    const VType time = timeType(stmt.flp);
    int64_t reject = 0;
    int64_t previous = 0;  // Time of the element before, while the times are static
    bool timesStatic = !waveform.after || evalInt(*waveform.after, previous);
    if (delays.reject && timesStatic && !m_maybeDead && evalInt(*delays.reject, reject)
        && (reject < 0 || reject > previous)) {
        delays.reject->flp->v3error("VHDL: pulse rejection limit is negative or longer than the "
                                    "delay (IEEE 1076-2008 10.5.2.1).");
        return nullptr;
    }
    AstNodeStmt* stmtsp = nullptr;
    const auto add = [&](const Expr& value, const Expr* afterp, bool first) {
        int64_t fs = 0;
        const bool isStatic = !afterp || evalInt(*afterp, fs);
        if (!first && timesStatic && isStatic && !m_maybeDead && fs <= previous) {
            value.flp->v3error("VHDL: waveform element is not later than the one before it "
                               "(IEEE 1076-2008 10.5.2.2).");
            return false;
        }
        previous = fs;
        timesStatic = isStatic;
        AstNodeStmt* const assignsp = takePendingFor(lowerAssign(*newAssign(value)));
        if (!assignsp) return true;
        stmtsp = AstNode::addNextNull(stmtsp, assignsp);
        if (first && isStatic && fs == 0) return true;  // Due in the next delta
        AstNodeExpr* const countp
            = isStatic ? makeTimeConst(stmt.flp, fs) : lowerExpr(*afterp, &time);
        if (!countp) return false;
        AstDelay* const delayp
            = new AstDelay{stmt.flp, isStatic ? countp : resizeExpr(countp, time, stmt.flp),
                           /*isCycleDelay:*/ !first};
        checkDelay(delayp->lhsp(), "10.5.2.2");
        if (first && (delays.transport || delays.reject)) {
            // `transport` keeps every earlier transaction, as a limit of zero does
            AstNodeExpr* const limitp
                = delays.transport ? makeTimeConst(stmt.flp, 0) : lowerExpr(*delays.reject, &time);
            if (!limitp) {
                delayp->deleteTree();
                return false;
            }
            delayp->rhsp(resizeExpr(limitp, time, stmt.flp));
        }
        if (AstNodeStmt* const pendingp = takePendingStmts()) {
            // Temporaries of the times
            stmtsp = AstNode::addNext<AstNodeStmt, AstNodeStmt>(pendingp, stmtsp);
        }
        assignsp->foreachAndNext(
            [&](AstAssignDly* assignp) { assignp->timingControlp(delayp->cloneTree(false)); });
        VL_DO_DANGLING(delayp->deleteTree(), delayp);
        return true;
    };
    bool ok = add(*stmt.value, waveform.after.get(), true);
    for (const auto& element : waveform.more) {
        ok = ok && add(*element.first, element.second.get(), false);
    }
    if (!ok && stmtsp) VL_DO_CLEAR(stmtsp->deleteTree(), stmtsp = nullptr);
    return stmtsp;
}

//! The assignments of a process to a signal that some of them assign with a delay
struct Lowering::DelayedDriver final {
    std::vector<AstAssignDly*> assignps;  // In source order
    std::vector<std::pair<int, int>> parts;  // Least significant bit and width driven by each
    bool delayed = false;  // One has a delay
    bool highZ = false;  // One drives a 'Z'
};

//! Give each signal that a process assigns with a delay its pending transactions. Returns the
//! statements that the process starts with.
AstNodeStmt* Lowering::lowerDrivers(AstNode* processp) {
    packRealTargets(processp, *m_designp);
    std::map<AstVar*, DelayedDriver, AstVarLess> drivers;
    processp->foreach([&](AstAssignDly* assignp) {
        AstVarRef* const refp = VN_CAST(assignp->lhsp()->baseFromp(true), VarRef);
        if (!refp) {
            if (assignp->timingControlp()) {
                unsupportedError(assignp->fileline(), "delayed assignment to this target");
            }
            return;
        }
        if (m_variables.count(refp->varp())) return;
        DelayedDriver& driver = drivers[refp->varp()];
        driver.assignps.push_back(assignp);
        int lsb = 0;
        int width = 0;
        selectedBits(refp, lsb, width);
        driver.parts.emplace_back(lsb, width);
        driver.delayed = driver.delayed || assignp->timingControlp();
        driver.highZ = driver.highZ || astHasZ(assignp->rhsp());
    });
    AstNodeStmt* initsp = nullptr;
    for (auto& entry : drivers) {
        if (entry.second.delayed) {
            initsp = AstNode::addNextNull(initsp, lowerDriver(entry.first, entry.second));
        }
    }
    return initsp;
}

//! Whether a type has a scalar of several bits, such as an integer
static bool hasWideScalar(const VType& type) {
    if (type.kind == VType::RECORD) {
        const std::vector<VField>& fields = type.fields.data();
        return std::any_of(fields.begin(), fields.end(),
                           [](const VField& field) { return hasWideScalar(*field.type); });
    }
    if (type.isCharacter()) return true;
    if (type.isVector()) return type.elemp && hasWideScalar(*type.elemp);
    return type.width > 1;
}

//! Narrow a type to its element or field that has all the given bits, as deep as there is one.
//! Returns where they start in it.
static int narrowType(VType& type, int lsb, int width) {
    while (true) {
        VType part;
        if (type.kind == VType::RECORD) {
            for (const VField& field : type.fields.data()) {
                if (lsb < field.offset || lsb + width > field.offset + field.type->width) continue;
                part = *field.type;
                lsb -= field.offset;
                break;
            }
        } else if (type.kind == VType::ARRAY && type.elemp
                   && lsb / type.elemWidth == (lsb + width - 1) / type.elemWidth) {
            part = *type.elemp;
            lsb %= type.elemWidth;
        }
        if (!part.dtp || !hasWideScalar(part)) return lsb;
        type = part;
    }
}

//! Clear all bits of each scalar that has a clear bit in `varp`, which has the layout of the
//! type from the bit `lsbp` up
AstNodeStmt* Lowering::joinScalars(AstVar* varp, const VType& type, AstNodeExpr* lsbp) {
    FileLine* const flp = lsbp->fileline();
    if (!hasWideScalar(type)) {
        lsbp->deleteTree();
        return nullptr;
    }
    const VType index = intType(flp);
    const auto offset = [&](AstNodeExpr* byp) {
        AstNodeExpr* const sump = new AstAdd{flp, lsbp->cloneTree(false), byp};
        sump->dtypep(index.dtp);
        return sump;
    };
    AstNodeStmt* stmtsp = nullptr;
    if (type.kind == VType::RECORD) {
        for (const VField& field : type.fields.data()) {
            stmtsp = AstNode::addNextNull(
                stmtsp, joinScalars(varp, *field.type, offset(makeIntConst(flp, field.offset))));
        }
        lsbp->deleteTree();
        return stmtsp;
    }
    if (type.isVector() && !type.isCharacter()) {
        AstVar* const stepp
            = newProcessVar(flp, "__Vdrv_" + std::to_string(++m_loopSeq) + "__element", index.dtp);
        const auto step = [&]() { return new AstVarRef{flp, stepp, VAccess::READ}; };
        AstNodeExpr* const inRangep = new AstLtS{flp, step(), makeIntConst(flp, type.width)};
        inRangep->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        AstLoop* const loopp = new AstLoop{flp};
        loopp->addStmtsp(new AstLoopTest{flp, loopp, inRangep});
        loopp->addStmtsp(joinScalars(varp, *type.elemp, offset(step())));
        AstNodeExpr* const nextp = new AstAdd{flp, step(), makeIntConst(flp, type.elemWidth)};
        nextp->dtypep(index.dtp);
        loopp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, stepp, VAccess::WRITE}, nextp});
        lsbp->deleteTree();
        return AstNode::addNext<AstNodeStmt, AstNodeStmt>(
            new AstAssign{flp, new AstVarRef{flp, stepp, VAccess::WRITE}, makeIntConst(flp, 0)},
            loopp);
    }
    AstNodeDType* const dtp
        = findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, type.width);
    const auto scalar = [&](VAccess access) {
        AstSel* const selp = new AstSel{flp, new AstVarRef{flp, varp, access},
                                        lsbp->cloneTree(false), type.width};
        selp->dtypep(dtp);
        return selp;
    };
    AstNodeExpr* const allp = new AstRedAnd{flp, scalar(VAccess::READ)};
    allp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
    AstNodeExpr* const joinedp = new AstReplicate{flp, allp, static_cast<uint32_t>(type.width)};
    joinedp->dtypep(dtp);
    AstNodeStmt* const joinp = new AstAssign{flp, scalar(VAccess::WRITE), joinedp};
    VL_DO_DANGLING(lsbp->deleteTree(), lsbp);
    return joinp;
}

//! Lower the assignments of a process to one signal. Each puts a request into a queue, and a fork
//! of the process, a delta later, applies the requests in order: this code is there once, and an
//! assignment may be in the process many times, as a loop is unrolled.
AstNodeStmt* Lowering::lowerDriver(AstVar* varp, DelayedDriver& driver) {
    FileLine* const flp = driver.assignps.front()->fileline();
    const bool real = varp->dtypep()->isDouble();
    const VType time = timeType(flp);
    // The parts of the signal that the process drives, without overlaps
    std::sort(driver.parts.begin(), driver.parts.end());
    std::vector<std::pair<int, int>> parts;
    for (const auto& next : driver.parts) {
        if (!parts.empty() && next.first <= parts.back().first + parts.back().second) {
            parts.back().second
                = std::max(parts.back().second, next.first + next.second - parts.back().first);
        } else {
            parts.push_back(next);
        }
    }
    // The smallest part of the signal that has all of them and whole scalars. The variables of
    // the driver hold this one.
    const auto typeIt = m_designp->signalTypes.find(varp);
    VType type
        = typeIt != m_designp->signalTypes.end() ? *typeIt->second : typeOfDType(varp->dtypep());
    int origin = parts.front().first;
    int width = parts.back().first + parts.back().second - origin;
    if (hasWideScalar(type)) {
        origin -= narrowType(type, origin, width);
        width = type.width;
    }
    const auto bitsOf = [&](int bits) {
        return findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, bits);
    };
    AstNodeDType* const bitp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    AstNodeDType* const bitsp = bitsOf(width);
    // A request, from the least significant bit up: the value, which of its bits are 'Z' if any
    // ever is, the bits it assigns and its time, which make a transaction, and then the pulse
    // rejection limit, whether it only follows the element before it in the waveform, and
    // whether it has no delay
    const int maskLsb = driver.highZ ? 2 * width : width;
    const int timeLsb = maskLsb + width;
    const int limitLsb = timeLsb + time.width;
    const int appendBit = limitLsb + time.width;
    const int directBit = appendBit + 1;
    AstNodeDType* const entryDtp = bitsOf(limitLsb);
    AstNodeDType* const requestDtp = bitsOf(directBit + 1);

    const std::string prefix = "__Vdrv_" + std::to_string(++m_loopSeq) + "__";
    const auto newVar = [&](const char* name, AstNodeDType* dtp) {
        return newProcessVar(flp, prefix + name, dtp);
    };
    const auto newQueue = [&](const char* name, AstNodeDType* dtp) {
        AstQueueDType* const queueDtp = new AstQueueDType{flp, dtp, nullptr};
        m_rootp->typeTablep()->addTypesp(queueDtp);
        return newVar(name, queueDtp);
    };
    // Of an assignment
    AstVar* const requestsp = newQueue("requests", requestDtp);
    AstVar* const requestp = newVar("request", requestDtp);
    AstVar* const toggleVarp = newVar("toggle", findBasic(flp, VBasicDTypeKwd::BIT));
    AstVar* const valuep = newVar("value", bitsp);
    AstVar* const highZp = driver.highZ ? newVar("highz", bitsp) : nullptr;
    AstVar* const maskp = newVar("mask", bitsp);
    AstVar* const delayp = newVar("delay", time.dtp);
    // Of the fork
    AstVar* const pendingp = newQueue("pending", entryDtp);
    AstVar* const takenp = newVar("taken", requestDtp);
    AstVar* const entryp = newVar("entry", entryDtp);
    AstVar* const indexp = newVar("index", intType(flp).dtp);
    AstVar* const keepp = newVar("keep", bitsp);  // Bits of an old transaction that stay
    AstVar* const runp = newVar("run", bitsp);  // Bits whose later transactions have the value
    AstVar* const samep = newVar("same", bitsp);  // Bits of scalars that have the value
    AstVar* const wakep = newVar("wake", time.dtp);  // The time a transaction waited for
    AstVar* const drivenp = newVar("driven", bitsp);  // The current value of the driver
    AstVar* const drivenZp = driver.highZ ? newVar("drivenz", bitsp) : nullptr;
    m_designp->delayedValueps.emplace(valuep, drivenp);

    const auto read = [&](AstVar* readp) { return new AstVarRef{flp, readp, VAccess::READ}; };
    const auto write = [&](AstVar* writep) { return new AstVarRef{flp, writep, VAccess::WRITE}; };
    const auto typed = [](AstNodeExpr* exprp, AstNodeDType* dtp) {
        exprp->dtypep(dtp);
        return exprp;
    };
    const auto bit = [&](AstNodeExpr* exprp) { return typed(exprp, bitp); };
    const auto bits = [&](AstNodeExpr* exprp) { return typed(exprp, bitsp); };
    const auto logicAnd
        = [&](AstNodeExpr* lp, AstNodeExpr* rp) { return bits(new AstAnd{flp, lp, rp}); };
    const auto logicOr
        = [&](AstNodeExpr* lp, AstNodeExpr* rp) { return bits(new AstOr{flp, lp, rp}); };
    const auto logicNot = [&](AstNodeExpr* exprp) { return bits(new AstNot{flp, exprp}); };
    const auto fill = [&](int fillWidth, bool one) {
        V3Number num{flp, fillWidth, 0};
        if (one) num.setAllBits1();
        return typed(new AstConst{flp, num}, bitsOf(fillWidth));
    };
    const auto assign = [&](AstVar* writep, AstNodeExpr* rhsp) {
        return new AstAssign{flp, write(writep), rhsp};
    };
    const auto add = [](AstNodeStmt*& listp, AstNodeStmt* nodep) {
        listp = AstNode::addNextNull(listp, nodep);
    };
    const auto method = [&](AstVar* queuep, VCMethod name, AstVar* argp) {
        AstCMethodHard* const callp
            = new AstCMethodHard{flp, write(queuep), name, argp ? read(argp) : nullptr};
        callp->dtypeSetVoid();
        return callp->makeStmt();
    };
    const auto size = [&](AstVar* queuep) {
        return typed(new AstCMethodHard{flp, read(queuep), VCMethod::DYN_SIZE}, intType(flp).dtp);
    };
    const auto part = [&](AstVar* fromp, int lsb, AstNodeDType* dtp) {
        return typed(new AstSel{flp, read(fromp), lsb, dtp->width()}, dtp);
    };
    const auto step = [&](int by) {
        return assign(
            indexp, typed(new AstAdd{flp, read(indexp), makeIntConst(flp, by)}, intType(flp).dtp));
    };
    const auto load
        = [&]() { return assign(entryp, new AstQueueSel{flp, read(pendingp), read(indexp)}); };
    const auto newLoop = [&](AstNodeExpr* condp) {
        AstLoop* const loopp = new AstLoop{flp};
        loopp->addStmtsp(new AstLoopTest{flp, loopp, bit(condp)});
        return loopp;
    };
    const auto select = [&](AstNodeExpr* fromp, int lsb, int selWidth) -> AstNodeExpr* {
        if (fromp->width() == selWidth) return fromp;
        return typed(new AstSel{flp, fromp, lsb, selWidth}, bitsOf(selWidth));
    };
    // Give the driver some bits of a transaction
    const auto merge = [&](AstVar* fromp) {
        AstNodeStmt* stmtsp = nullptr;
        for (AstVar* const intop : {drivenp, drivenZp}) {
            if (!intop) continue;
            add(stmtsp,
                assign(intop, logicOr(logicAnd(read(intop), logicNot(part(fromp, maskLsb, bitsp))),
                                      logicAnd(part(fromp, intop == drivenp ? 0 : width, bitsp),
                                               part(fromp, maskLsb, bitsp)))));
        }
        return stmtsp;
    };

    AstNodeExpr* waitp = nullptr;  // The delay of every assignment, if it is static and the same
    bool sameWait = true;
    for (AstAssignDly* const assignp : driver.assignps) {
        AstDelay* const clausep = VN_AS(assignp->timingControlp(), Delay);
        if (!clausep) continue;
        AstNodeExpr* const countp = clausep->lhsp();
        if (!VN_IS(countp, Const) || (waitp && !waitp->sameTree(countp))) sameWait = false;
        if (!waitp) waitp = countp->cloneTree(false);
    }

    for (AstAssignDly* const assignp : driver.assignps) {
        AstDelay* const clausep = assignp->timingControlp()
                                      ? VN_AS(assignp->timingControlp()->unlinkFrBack(), Delay)
                                      : nullptr;
        const bool whole = VN_IS(assignp->lhsp(), VarRef);
        AstNodeStmt* stmtsp = nullptr;
        // Assign the same part of a variable of the driver
        const auto set = [&](AstVar* intop, AstNodeExpr* rhsp) {
            if (!whole) add(stmtsp, assign(intop, fill(width, false)));
            AstNodeExpr* const lhsp = assignp->lhsp()->cloneTree(false);
            AstVarRef* const refp = VN_AS(lhsp->baseFromp(true), VarRef);
            refp->varp(intop);
            refp->dtypep(bitsp);
            if (origin) {
                AstNodeExpr* const lsbp = VN_AS(refp->backp(), Sel)->lsbp();
                AstConst* const constp = foldStatic(lsbp);
                lsbp->replaceWith(makeIntConst(flp, static_cast<int>(constp->toUInt()) - origin));
                VL_DO_DANGLING(lsbp->deleteTree(), lsbp);
                VL_DO_DANGLING(constp->deleteTree(), constp);
            }
            if (!whole) lhsp->dtypeFrom(rhsp);
            add(stmtsp, newVariableAssign(flp, lhsp, rhsp));
        };
        AstNodeExpr* rhsp = assignp->rhsp()->cloneTree(false);
        if (highZp) {
            AstNodeExpr* const rhsZp = maskOf(rhsp, 'z', {});
            rhsZp->dtypep(bitsOf(rhsp->width()));
            set(highZp, rhsZp);
            clearBits(rhsp, 'z');
        }
        set(maskp, fill(rhsp->width(), true));
        if (real) rhsp = bits(new AstRealToBits{flp, rhsp});
        set(valuep, rhsp);

        AstNodeExpr* const countp = clausep ? clausep->lhsp()->unlinkFrBack() : nullptr;
        AstNodeExpr* limitp
            = clausep && clausep->rhsp() ? clausep->rhsp()->unlinkFrBack() : nullptr;
        if (countp) add(stmtsp, assign(delayp, countp->cloneTree(false)));
        // An inertial delay rejects every pulse shorter than itself
        if (!limitp && countp) limitp = read(delayp);
        if (!limitp) limitp = makeTimeConst(flp, 0);
        AstNodeExpr* packedp = read(valuep);
        const auto pack = [&](AstNodeExpr* highp) {
            const int packedWidth = highp->width() + packedp->width();
            packedp = typed(new AstConcat{flp, highp, packedp}, bitsOf(packedWidth));
        };
        if (highZp) pack(read(highZp));
        pack(read(maskp));
        AstNodeExpr* const nowp = makeNow(flp);
        pack(countp ? typed(new AstAdd{flp, nowp, read(delayp)}, time.dtp) : nowp);
        pack(limitp);
        pack(fill(1, clausep && clausep->isCycleDelay()));
        AstNodeExpr* zerop = nullptr;  // Whether a run-time delay is zero, so due in a delta
        if (countp && !VN_IS(countp, Const)) {
            zerop = bit(new AstEq{flp, read(delayp), makeTimeConst(flp, 0)});
        }
        pack(zerop ? zerop->cloneTree(false) : fill(1, !countp));
        add(stmtsp, assign(requestp, packedp));
        add(stmtsp, method(requestsp, VCMethod::ARRAY_PUSH_BACK, requestp));
        AstNodeExpr* const inversep
            = typed(new AstNot{flp, read(toggleVarp)}, toggleVarp->dtypep());
        add(stmtsp, new AstAssignDly{flp, write(toggleVarp), inversep});
        assignp->addHereThisAsNext(stmtsp);
        if (countp) {
            if (zerop) {
                assignp->replaceWith(new AstIf{flp, zerop, assignp->cloneTree(false)});
            } else {
                assignp->unlinkFrBack();
            }
            assignp->deleteTree();
            countp->deleteTree();
            clausep->deleteTree();
        }
    }

    // Delete the transactions that a new one replaces (IEEE 1076-2008 10.5.2.2), from the last to
    // the first. Those of one bit are in the order of their times.
    const auto before = [&](AstNodeExpr* laterp) {
        AstNodeExpr* timep = part(entryp, timeLsb, time.dtp);
        if (laterp) timep = typed(new AstAdd{flp, timep, laterp}, time.dtp);
        return bit(new AstLtS{flp, timep, part(takenp, timeLsb, time.dtp)});
    };
    AstNodeStmt* windowsp = assign(
        samep, logicNot(bits(new AstXor{flp, part(entryp, 0, bitsp), part(takenp, 0, bitsp)})));
    if (highZp) {
        AstNodeExpr* const sameZp = logicNot(
            bits(new AstXor{flp, part(entryp, width, bitsp), part(takenp, width, bitsp)}));
        add(windowsp, assign(samep, logicAnd(read(samep), sameZp)));
    }
    add(windowsp, joinScalars(samep, type, makeIntConst(flp, 0)));
    add(windowsp, assign(keepp, logicAnd(read(runp), read(samep))));
    add(windowsp,
        assign(runp, logicAnd(read(runp),
                              logicOr(read(keepp), logicNot(part(entryp, maskLsb, bitsp))))));
    AstNodeStmt* const limitedp = new AstIf{flp, before(part(takenp, limitLsb, time.dtp)),
                                            assign(keepp, fill(width, true)), windowsp};
    AstLoop* const deletep = newLoop(new AstGtS{flp, read(indexp), makeIntConst(flp, 0)});
    deletep->addStmtsp(step(-1));
    deletep->addStmtsp(load());
    deletep->addStmtsp(
        new AstIf{flp, before(nullptr), limitedp, assign(keepp, fill(width, false))});
    deletep->addStmtsp(
        assign(keepp, logicAnd(part(entryp, maskLsb, bitsp),
                               logicOr(read(keepp), logicNot(part(takenp, maskLsb, bitsp))))));
    AstNodeStmt* storep = new AstAssign{
        flp, typed(new AstSel{flp, write(entryp), maskLsb, width}, bitsp), read(keepp)};
    add(storep,
        new AstAssign{flp, new AstQueueSel{flp, write(pendingp), read(indexp)}, read(entryp)});
    deletep->addStmtsp(new AstIf{flp, bit(new AstRedOr{flp, read(keepp)}), storep,
                                 method(pendingp, VCMethod::DYN_ERASE, indexp)});
    AstNodeStmt* replacesp = assign(runp, part(takenp, maskLsb, bitsp));
    add(replacesp, assign(indexp, size(pendingp)));
    add(replacesp, deletep);

    // Drive the signal with the transactions that are due. A time that is not a multiple of the
    // time precision is due when its wait ends.
    AstNodeStmt* maturesp = nullptr;
    add(maturesp, assign(keepp, fill(width, false)));  // Bits that are due
    add(maturesp, assign(indexp, makeIntConst(flp, 0)));
    AstLoop* const maturep = newLoop(new AstLtS{flp, read(indexp), size(pendingp)});
    maturep->addStmtsp(load());
    AstNodeStmt* const duep = merge(entryp);
    duep->addNext(assign(keepp, logicOr(read(keepp), part(entryp, maskLsb, bitsp))));
    duep->addNext(method(pendingp, VCMethod::DYN_ERASE, indexp));
    maturep->addStmtsp(new AstIf{
        flp, bit(new AstLteS{flp, part(entryp, timeLsb, time.dtp), read(wakep)}), duep, step(1)});
    add(maturesp, maturep);
    AstNodeStmt* drivesp = nullptr;
    for (const auto& range : parts) {
        const bool whole = range.second == varp->width();
        const auto ofDriver = [&](AstVar* fromp) {
            return select(read(fromp), range.first - origin, range.second);
        };
        AstNodeExpr* rhsp = ofDriver(drivenp);
        if (real) {
            rhsp = typed(new AstBitsToRealD{flp, rhsp}, varp->dtypep());
        } else if (driver.highZ) {
            AstNodeDType* const dtp = rhsp->dtypep();
            rhsp = typed(new AstBufIf1{flp, typed(new AstNot{flp, ofDriver(drivenZp)}, dtp), rhsp},
                         dtp);
        } else if (whole && VN_IS(varp->dtypep()->skipRefToEnump(), EnumDType)) {
            rhsp = new AstCast{flp, rhsp, varp->dtypep()};
        }
        add(drivesp, new AstAssignDly{flp, select(write(varp), range.first, range.second), rhsp});
    }
    add(maturesp, new AstIf{flp, bit(new AstRedOr{flp, read(keepp)}), drivesp});
    AstNodeExpr* countp = waitp;
    if (!sameWait) {
        VL_DO_DANGLING(waitp->deleteTree(), waitp);
        countp = typed(new AstSub{flp, part(takenp, timeLsb, time.dtp), makeNow(flp)}, time.dtp);
    }
    AstNodeStmt* forkedsp = new AstAssign{flp, write(wakep), part(takenp, timeLsb, time.dtp),
                                          makeDelay(flp, countp)};
    add(forkedsp, maturesp);
    AstFork* const forkp = new AstFork{flp, VJoinType::JOIN_NONE};
    forkp->immediateStart(true);  // It takes the time of this transaction
    forkp->addForksp(new AstForkItem{flp, forkedsp});
    AstNodeStmt* latersp = assign(entryp, part(takenp, 0, entryDtp));
    add(latersp, method(pendingp, VCMethod::ARRAY_PUSH_BACK, entryp));
    add(latersp, forkp);

    AstCMethodHard* const popp
        = new AstCMethodHard{flp, write(requestsp), VCMethod::DYN_POP_FRONT};
    popp->dtypep(requestDtp);
    AstLoop* const applyp = newLoop(new AstLtS{flp, makeIntConst(flp, 0), size(requestsp)});
    applyp->addStmtsp(assign(takenp, popp));
    applyp->addStmtsp(new AstIf{flp, part(takenp, appendBit, bitp), nullptr, replacesp});
    applyp->addStmtsp(new AstIf{flp, part(takenp, directBit, bitp), merge(takenp), latersp});
    AstLoop* const foreverp = newLoop(fill(1, true));
    foreverp->addStmtsp(new AstEventControl{
        flp, new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_CHANGED, read(toggleVarp)}},
        nullptr});
    foreverp->addStmtsp(applyp);
    AstFork* const workerp = new AstFork{flp, VJoinType::JOIN_NONE};
    workerp->immediateStart(true);
    workerp->addForksp(new AstForkItem{flp, foreverp});

    AstNodeExpr* initialp = read(varp);
    initialp = real ? bits(new AstRealToBits{flp, initialp}) : select(initialp, origin, width);
    AstNodeStmt* initsp = assign(drivenp, initialp);
    m_designp->startValueps.insert(initsp);
    if (drivenZp) add(initsp, assign(drivenZp, fill(width, false)));
    add(initsp, workerp);
    return initsp;
}

//! Add the signals that the indexes of a target read
void Lowering::addTargetSignals(const Expr& target, std::vector<AstNodeExpr*>& signalps) {
    if (target.kind == Expr::AGG_POSITIONAL || target.kind == Expr::AGG_NAMED) {
        for (const ExprP& argp : target.args) addTargetSignals(*argp, signalps);
        return;
    }
    if (target.kind == Expr::EXTERNAL) return;
    if (target.a) addTargetSignals(*target.a, signalps);
    for (const ExprP& argp : target.args) addWaitSignals(*argp, signalps);
    for (const Expr* const boundp : {target.b.get(), target.c.get()}) {
        if (boundp) addWaitSignals(*boundp, signalps);
    }
}

//! Add the signals that resume the process a concurrent statement stands for: those that its
//! expressions name, or of a call, the actuals of the formals it can read (IEEE 1076-2008 11.4
//! to 11.6)
void Lowering::addStatementSignals(const Stmt& stmt, std::vector<AstNodeExpr*>& signalps) {
    if (stmt.kind == Stmt::CALL) {
        const Expr& call = *stmt.value;
        const std::vector<Declaration::Formal>& formals = call.declp->targetp()->formals;
        for (std::size_t i = 0; i < formals.size(); ++i) {
            const Expr* const actualp = actualOf(call, i);
            if (actualp && formals[i].mode != PortMode::OUTPUT) addWaitSignals(*actualp, signalps);
        }
        return;
    }
    for (const Expr* const exprp : expressionsOf(stmt)) {
        if (exprp == stmt.target.get()) {
            addTargetSignals(*exprp, signalps);
        } else {
            addWaitSignals(*exprp, signalps);
        }
    }
    const auto addAll = [&](const std::vector<StmtP>& stmts) {
        for (const StmtP& stmtp : stmts) addStatementSignals(*stmtp, signalps);
    };
    for (const auto& branch : stmt.branches) addAll(branch.second);
    for (const auto& item : stmt.caseItems) addAll(item.second);
}

//######################################################################
// Timing audit
//
// VHDL simulates delta cycles and sensitivity lists, and synthesis neither. The two agree where
// every process is a function of what it is sensitive to, or a register whose clock and data do
// not change in an order that delta cycles decide. The audit reports what it cannot show to be
// so, which leaves false alarms, but not silence, where it knows too little.

namespace {

//######################################################################
// Follow a process body or a port association bit by bit, to find which bits that it drives depend
// on which bits that it reads
//
// Adds a vertex for each bit that an assignment gives a value, with an edge from all that the
// value depends on: what the expression reads, and the conditions that decide whether the
// assignment runs. A variable is the assignments that may have given it its value, so using it
// again for something else connects nothing. An operator that does not work bit by bit connects
// all bits.
//
// The weight of an edge tells what it stands for, so that it can also be found where a driver gets
// its values from, and whether one of them is a 'Z'.

class BitFlow final {
public:
    //! The vertex of a bit of a signal, null if that is not to be followed
    using SignalBit = std::function<V3GraphVertex*(AstVar*, uint64_t)>;
    enum Weight : int {
        DEPENDS = 1,  // It has a part in the value, or decides which one is used
        COPIES  // It is the value itself, as long as the graph is one of values
    };
    //! Vertices that stand for the constant values, which makes the graph one of values
    struct Constants final {
        V3GraphVertex* valuep = nullptr;  // Any but 'Z'
        V3GraphVertex* highZp = nullptr;  // 'Z'
    };

private:
    // TYPES
    //! An assignment that may have given some bits their value
    struct Value final {
        uint64_t lo, hi;  // The bits
        const std::vector<V3GraphVertex*>* vertexps;  // One for all bits, or one for each
        uint64_t origin;  // The bit that the first of vertexps is for
        std::size_t id;  // Of vertexps
        V3GraphVertex* at(uint64_t bit) const {
            return (*vertexps)[vertexps->size() == 1 ? 0 : bit - origin];
        }
        bool operator<(const Value& that) const {
            return std::tie(id, lo) < std::tie(that.id, that.lo);
        }
    };
    //! In ascending order, and with no bit of the same assignment twice
    using Values = std::vector<Value>;
    struct Bits final {
        Values now;  // What a read of a variable may give
        Values next;  // What a signal may get at the end
    };
    using Flow = VhdlFlow<AstVar*, Bits>;
    //! A loop or a jump block around the current statement
    struct Exit final {
        const AstNode* nodep;
        V3GraphVertex* vtxp;  // What decides whether it ends early
        Flow::Meeting meeting;  // Of the paths to what follows
        bool jumped = false;  // Some path ends it early
    };
    //! Where the bits of an expression go
    using Target = std::function<V3GraphVertex*(uint64_t)>;

    // CONSTANTS
    static constexpr uint64_t MAX_BITS = 1 << 12;  // A wider value has one vertex

    // STATE
    V3Graph& m_graph;
    const SignalBit m_source;  // That of a signal which is read
    const SignalBit m_sink;  // That of a signal which is driven, empty if nothing goes there
    const Constants m_constants;
    std::deque<std::vector<V3GraphVertex*>> m_vertexps;  // Those of each Value
    std::vector<V3GraphVertex*> m_allps;  // Every vertex made here
    Flow m_flow;
    std::vector<Exit> m_exits;
    int m_jumps = 0;  // Number of jumps so far
    V3GraphVertex* m_controlp = nullptr;  // What decides whether the current statement runs
    bool m_live = true;  // Some run gets here
    bool m_followed = true;  // No statement or expression of an unknown kind

    // METHODS
    V3GraphVertex* newVertex() {
        m_allps.push_back(new V3GraphVertex{&m_graph});
        return m_allps.back();
    }
    void connect(V3GraphVertex* fromp, V3GraphVertex* top, Weight weight = DEPENDS) {
        if (fromp && top) new V3GraphEdge{&m_graph, fromp, top, weight};
    }
    //! Bits lo to hi - 1 of a variable go to those of a target from `at` on
    void read(AstVar* varp, uint64_t lo, uint64_t hi, const Target& target, uint64_t at,
              Weight weight) {
        if (varp->isParam()) return;
        for (const Value& value : m_flow[varp].now) {
            for (uint64_t bit = std::max(lo, value.lo); bit < std::min(hi, value.hi); ++bit) {
                connect(value.at(bit), target(at + bit - lo), weight);
            }
        }
        for (uint64_t bit = lo; bit < hi; ++bit) {
            V3GraphVertex* const vtxp = m_source(varp, bit);
            if (!vtxp && bit == lo) break;  // It is not to be followed
            connect(vtxp, target(at + bit - lo), weight);
        }
    }
    //! All that an expression reads goes to one vertex
    void readAll(AstNode* nodep, V3GraphVertex* vtxp) {
        nodep->foreach([&](AstVarRef* refp) {
            if (refp->access().isWriteOrRW()) {
                if (refp->access().isRW()) m_followed = false;
                return;
            }
            if (m_constants.valuep) return;  // It is no value itself
            bool exact = false;
            refBits(refp, exact).foreach([&](uint64_t lo, uint64_t hi) {
                read(refp->varp(), lo, hi, [&](uint64_t) { return vtxp; }, 0, DEPENDS);
            });
        });
    }
    V3GraphVertex* constant(const AstConst* constp, int bit) const {
        return constp->num().bitIsZ(bit) ? m_constants.highZp : m_constants.valuep;
    }
    //! All that an expression reads goes to one vertex, or all values that it may have
    void readWhole(AstNodeExpr* exprp, V3GraphVertex* vtxp) {
        readAll(exprp, vtxp);
        if (!m_constants.valuep) return;
        const Target target = [vtxp](uint64_t) { return vtxp; };
        passesOn(exprp, [&](AstNode* partp) {
            if (AstVarRef* const refp = VN_CAST(partp, VarRef)) {
                read(refp->varp(), 0, std::max(refp->varp()->width(), 1), target, 0, COPIES);
            } else if (const AstConst* const constp = VN_CAST(partp, Const)) {
                for (int bit = 0; bit < constp->width(); ++bit) {
                    connect(constant(constp, bit), vtxp, COPIES);
                }
            } else {
                connect(m_constants.valuep, vtxp, COPIES);
                const auto isHighZ = [](const AstConst* constp) { return constp->num().hasZ(); };
                const AstNodeFTaskRef* const callp = VN_CAST(partp, NodeFTaskRef);
                if (VN_IS(partp, BufIf1)
                    || (callp && callp->taskp() && callp->taskp()->exists(isHighZ))) {
                    connect(m_constants.highZp, vtxp, COPIES);
                }
            }
            return false;
        });
    }
    //! Bits lo to hi - 1 of an expression go to those of a target from `at` on
    void readBits(AstNodeExpr* exprp, uint64_t lo, uint64_t hi, const Target& target,
                  uint64_t at) {
        if (lo >= hi) return;
        if (const AstConst* const constp = VN_CAST(exprp, Const)) {
            for (uint64_t bit = lo; m_constants.valuep && bit < hi; ++bit) {
                connect(constant(constp, bit), target(at + bit - lo), COPIES);
            }
            return;
        }
        const auto widthOf = [](const AstNodeExpr* partp) -> uint64_t {
            return partp->dtypep() ? std::max(partp->width(), 0) : 0;
        };
        const uint64_t width = widthOf(exprp);
        if (AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
            if (refp->access().isWriteOrRW()) m_followed = false;
            read(refp->varp(), lo, hi, target, at, COPIES);
            return;
        }
        if (AstSel* const selp = VN_CAST(exprp, Sel)) {
            if (AstConst* const lsbp = Lowering::foldStatic(selp->lsbp())) {
                const uint64_t lsb = lsbp->toUInt();
                lsbp->deleteTree();
                readBits(selp->fromp(), lsb + lo, lsb + hi, target, at);
                return;
            }
        } else if (AstConcat* const concatp = VN_CAST(exprp, Concat)) {
            const uint64_t split = widthOf(concatp->rhsp());
            if (split && widthOf(concatp->lhsp()) + split == width) {
                readBits(concatp->rhsp(), lo, std::min(hi, split), target, at);
                const uint64_t from = std::max(lo, split);
                readBits(concatp->lhsp(), from - split, std::max(hi, split) - split, target,
                         at + from - lo);
                return;
            }
        } else if (AstCond* const condp = VN_CAST(exprp, Cond)) {
            if (widthOf(condp->thenp()) == width && widthOf(condp->elsep()) == width) {
                V3GraphVertex* const vtxp = newVertex();
                readAll(condp->condp(), vtxp);
                for (uint64_t bit = 0; bit < hi - lo; ++bit) connect(vtxp, target(at + bit));
                readBits(condp->thenp(), lo, hi, target, at);
                readBits(condp->elsep(), lo, hi, target, at);
                return;
            }
        } else if (m_constants.valuep) {
            // Below, as any other operator gives a new value
        } else if (VN_IS(exprp, And) || VN_IS(exprp, Or) || VN_IS(exprp, Xor)) {
            AstNodeBiop* const biopp = VN_AS(exprp, NodeBiop);
            if (widthOf(biopp->lhsp()) == width && widthOf(biopp->rhsp()) == width) {
                readBits(biopp->lhsp(), lo, hi, target, at);
                readBits(biopp->rhsp(), lo, hi, target, at);
                return;
            }
        } else if (VN_IS(exprp, Not) || VN_IS(exprp, Signed) || VN_IS(exprp, Unsigned)
                   || VN_IS(exprp, Extend)) {
            AstNodeExpr* const lhsp = VN_AS(exprp, NodeUniop)->lhsp();
            const uint64_t inner = widthOf(lhsp);
            if (inner == width || (inner && inner < width && VN_IS(exprp, Extend))) {
                readBits(lhsp, lo, std::min(hi, inner), target, at);
                return;
            }
        }
        V3GraphVertex* const vtxp = newVertex();
        readWhole(exprp, vtxp);
        for (uint64_t bit = 0; bit < hi - lo; ++bit) connect(vtxp, target(at + bit), COPIES);
    }
    static void foreachBit(const Bits& bits,
                           const std::function<void(uint64_t, V3GraphVertex*)>& f) {
        for (const Values* const valuesp : {&bits.now, &bits.next}) {
            for (const Value& value : *valuesp) {
                for (uint64_t bit = value.lo; bit < value.hi; ++bit) f(bit, value.at(bit));
            }
        }
    }
    //! These bits have another value now
    static void forget(Values& values, uint64_t lo, uint64_t hi) {
        Values kept;
        for (Value value : values) {
            if (value.lo < lo) {
                Value below = value;
                below.hi = std::min(value.hi, lo);
                kept.push_back(below);
            }
            value.lo = std::max(value.lo, hi);
            if (value.lo < value.hi) kept.push_back(value);
        }
        values = std::move(kept);
    }
    //! The bits may also have these values
    static void add(Values& values, const Values& others) {
        Values all;
        std::merge(values.begin(), values.end(), others.begin(), others.end(),
                   std::back_inserter(all));
        values.clear();
        for (const Value& value : all) {
            if (!values.empty() && values.back().id == value.id && values.back().hi >= value.lo) {
                values.back().hi = std::max(values.back().hi, value.hi);
            } else {
                values.push_back(value);
            }
        }
    }
    static void join(const AstVar*, Bits& joined, const Bits& bits, bool) {
        add(joined.now, bits.now);
        add(joined.next, bits.next);
    }
    //! Continue where these paths meet, which nothing gets to if there are none
    void finish(Flow::Meeting meeting) {
        m_live = meeting.reached();
        m_flow.finish(std::move(meeting), join);
    }
    void finishExit() {
        Flow::Meeting meeting = std::move(m_exits.back().meeting);
        m_exits.pop_back();
        finish(std::move(meeting));
    }
    static Values& part(Bits& bits, bool signal) { return signal ? bits.next : bits.now; }
    void assign(AstNodeAssign* assignp) {
        std::vector<AstVarRef*> refps;
        assignp->lhsp()->foreach([&](AstVarRef* refp) {
            if (refp->access().isWriteOrRW()) refps.push_back(refp);
        });
        const uint64_t rhsWidth = assignp->rhsp()->dtypep() ? assignp->rhsp()->width() : 0;
        const bool signal = !VN_IS(assignp, Assign);
        std::vector<std::pair<AstVar*, Value>> newValues;
        for (AstVarRef* const refp : refps) {
            int lsb = 0;
            int width = 0;
            const bool exact = selectedBits(refp, lsb, width);
            const uint64_t lo = lsb;
            const uint64_t hi = lo + std::max(width, 1);
            // The target is the reference with selects around it
            const bool parallel = exact && refps.size() == 1 && hi - lo == rhsWidth
                                  && rhsWidth <= MAX_BITS
                                  && assignp->lhsp()->baseFromp(true) == refp;
            m_vertexps.emplace_back();
            std::vector<V3GraphVertex*>& vertexps = m_vertexps.back();
            for (uint64_t i = 0; i < (parallel ? rhsWidth : 1); ++i) {
                vertexps.push_back(newVertex());
                connect(m_controlp, vertexps.back());
            }
            if (m_sink && VN_IS(assignp, AssignDly) && isHold(assignp)) {
                // What it keeps is no input of it
                readAll(assignp->lhsp(), vertexps[0]);
            } else if (parallel) {
                readBits(
                    assignp->rhsp(), 0, rhsWidth, [&](uint64_t bit) { return vertexps[bit]; }, 0);
            } else {
                readWhole(assignp->rhsp(), vertexps[0]);
                readAll(assignp->lhsp(), vertexps[0]);
            }
            newValues.emplace_back(refp->varp(), Value{lo, hi, &vertexps, lo, m_vertexps.size()});
            if (exact) forget(part(m_flow.change(refp->varp()), signal), lo, hi);
        }
        for (const auto& entry : newValues) {
            part(m_flow.change(entry.first), signal).push_back(entry.second);
        }
    }
    void branches(AstNode* selectorp, const std::vector<AstNode*>& stmtps) {
        VL_RESTORER(m_controlp);
        V3GraphVertex* const vtxp = newVertex();
        connect(m_controlp, vtxp);
        readAll(selectorp, vtxp);
        m_controlp = vtxp;
        Flow::Meeting meeting = m_flow.start();
        for (AstNode* const stmtp : stmtps) {
            m_live = true;
            statements(stmtp);
            if (m_live) m_flow.meet(meeting, join);
            m_flow.rewind(meeting);
        }
        finish(std::move(meeting));
    }
    //! Follow statements that may run again after they have run, which then find all that the run
    //! before has left: the values of variables, and those that signals are to get
    void repeated(AstNode* stmtsp) {
        struct Carried final {
            AstVar* varp;
            bool signal;
            Value value;
        };
        std::vector<Carried> carried;
        std::map<std::pair<bool, AstVar*>, VIntervalSet<uint64_t>> written;
        stmtsp->foreachAndNext([&](AstNodeAssign* assignp) {
            assignp->lhsp()->foreach([&](AstVarRef* refp) {
                bool exact = false;
                if (!refp->access().isWriteOrRW()) return;
                written[{!VN_IS(assignp, Assign), refp->varp()}].add(refBits(refp, exact));
            });
        });
        for (const auto& entry : written) {
            const bool signal = entry.first.first;
            AstVar* const varp = entry.first.second;
            entry.second.foreach([&](uint64_t lo, uint64_t hi) {
                m_vertexps.emplace_back();
                std::vector<V3GraphVertex*>& vertexps = m_vertexps.back();
                const uint64_t count = hi - lo <= MAX_BITS ? hi - lo : 1;
                for (uint64_t i = 0; i < count; ++i) vertexps.push_back(newVertex());
                const Value value{lo, hi, &vertexps, lo, m_vertexps.size()};
                carried.push_back({varp, signal, value});
                part(m_flow.change(varp), signal).push_back(value);
            });
        }
        statements(stmtsp);
        if (!m_live) return;
        for (const Carried& entry : carried) {
            const Value& again = entry.value;
            const Bits& bits = m_flow[entry.varp];
            for (const Value& value : entry.signal ? bits.next : bits.now) {
                if (value.id == again.id) continue;
                for (uint64_t bit = std::max(again.lo, value.lo);
                     bit < std::min(again.hi, value.hi); ++bit) {
                    connect(value.at(bit), again.at(bit), COPIES);
                }
            }
        }
    }
    void loop(AstLoop* nodep) {
        if (!nodep->stmtsp()) return;
        VL_RESTORER(m_controlp);
        V3GraphVertex* const vtxp = newVertex();
        connect(m_controlp, vtxp);
        m_controlp = vtxp;
        m_exits.push_back({nodep, vtxp, m_flow.start()});
        repeated(nodep->stmtsp());
        finishExit();
    }
    void statement(AstNode* nodep) {
        if (AstNodeAssign* const assignp = VN_CAST(nodep, NodeAssign)) {
            if (assignp->timingControlp()) m_followed = false;
            assign(assignp);
        } else if (AstIf* const ifp = VN_CAST(nodep, If)) {
            const int value = constantCondition(ifp->condp(), KnownValues{});
            if (value >= 0) {
                statements(value ? ifp->thensp() : ifp->elsesp());
            } else {
                branches(ifp->condp(), {ifp->thensp(), ifp->elsesp()});
            }
        } else if (AstCase* const casep = VN_CAST(nodep, Case)) {
            std::vector<AstNode*> stmtps;
            for (AstCaseItem* itemp = casep->itemsp(); itemp;
                 itemp = VN_AS(itemp->nextp(), CaseItem)) {
                stmtps.push_back(itemp->stmtsp());
            }
            if (!stmtps.empty()) branches(casep->exprp(), stmtps);
        } else if (AstLoop* const loopp = VN_CAST(nodep, Loop)) {
            loop(loopp);
        } else if (AstLoopTest* const testp = VN_CAST(nodep, LoopTest)) {
            const auto it = std::find_if(m_exits.rbegin(), m_exits.rend(),
                                         [](const Exit& exit) { return VN_IS(exit.nodep, Loop); });
            const int value = constantCondition(testp->condp(), KnownValues{});
            readAll(testp->condp(), it->vtxp);
            if (m_controlp != it->vtxp) connect(m_controlp, it->vtxp);
            if (value <= 0) m_flow.meet(it->meeting, join);
            if (!value) m_live = false;
        } else if (AstJumpBlock* const blockp = VN_CAST(nodep, JumpBlock)) {
            m_exits.push_back({blockp, newVertex(), m_flow.start()});
            statements(blockp->stmtsp());
            if (m_live) m_flow.meet(m_exits.back().meeting, join);
            finishExit();
        } else if (const AstJumpGo* const gop = VN_CAST(nodep, JumpGo)) {
            // It decides what runs up to the end of the block, and in the loops within that
            ++m_jumps;
            for (auto it = m_exits.rbegin(); it != m_exits.rend(); ++it) {
                const bool found = it->nodep == gop->blockp();
                if (found || VN_IS(it->nodep, Loop)) {
                    if (m_controlp != it->vtxp) connect(m_controlp, it->vtxp);
                    it->jumped = true;
                }
                if (!found) continue;
                m_flow.meet(it->meeting, join);
                break;
            }
            m_live = false;
        } else if (!VN_IS(nodep, Comment) && !VN_IS(nodep, Display) && !VN_IS(nodep, Stop)
                   && !VN_IS(nodep, Finish)) {
            m_followed = false;
        }
    }
    void statements(AstNode* stmtsp) {
        VL_RESTORER(m_controlp);
        for (; stmtsp && m_live; stmtsp = stmtsp->nextp()) {
            const int before = m_jumps;
            statement(stmtsp);
            if (before == m_jumps || !m_live) continue;
            V3GraphVertex* const vtxp = newVertex();
            connect(m_controlp, vtxp);
            for (const Exit& exit : m_exits) {
                if (exit.jumped) connect(exit.vtxp, vtxp);
            }
            m_controlp = vtxp;
        }
    }

public:
    // CONSTRUCTORS
    BitFlow(V3Graph& graph, const SignalBit& signalBit)
        : m_graph(graph)  // Need () or GCC 4.8 false warning
        , m_source{signalBit}
        , m_sink{signalBit}
        , m_constants{} {}
    //! Only for the values of what is driven, which foreachValue() gives
    BitFlow(V3Graph& graph, const SignalBit& source, const Constants& constants)
        : m_graph(graph)  // Need () or GCC 4.8 false warning
        , m_source{source}
        , m_constants{constants} {}
    ~BitFlow() = default;
    VL_UNCOPYABLE(BitFlow);

    // METHODS
    //! Add the statements of a process, or a concurrent assignment. False if some of them could
    //! not be followed.
    bool addBlock(AstNode* nodep) {
        if (const AstNodeProcedure* const procedurep = VN_CAST(nodep, NodeProcedure)) {
            if (m_constants.valuep) {  // A register keeps the values of its variables
                repeated(procedurep->stmtsp());
            } else {
                statements(procedurep->stmtsp());
            }
        } else {
            statement(nodep);
        }
        if (!m_sink || !m_live) return m_followed;
        m_flow.foreach([&](AstVar* varp, const Bits& bits) {
            foreachBit(bits, [&](uint64_t bit, V3GraphVertex* vtxp) {
                connect(vtxp, m_sink(varp, bit), COPIES);
            });
        });
        return m_followed;
    }
    //! Call a function with the bits that a signal gets, and the vertex of each value they may
    //! have
    void foreachValue(AstVar* varp, const std::function<void(uint64_t, V3GraphVertex*)>& f) const {
        if (m_live) foreachBit(m_flow[varp], f);
    }
    //! Add an expression that is connected to all bits of a port
    void addActual(AstNodeExpr* exprp, const Target& port, uint64_t width) {
        readBits(exprp, 0, width, port, 0);
    }
    //! The vertices made here
    const std::vector<V3GraphVertex*>& vertexps() const { return m_allps; }
};

//######################################################################
// Find the registers that delta cycles may decide the value of
//
// In VHDL a register runs one delta after each signal between it and the source of its clock.
// A register that samples what another one drives therefore gets the old value while both use
// the same clock signal, and may get the new one where their clocks are different signals that
// change in the same time step. The design is seen as nets and what drives them, per instance.
// A clock is primary if nothing in the design drives it: it changes in the first delta, before
// any register. A register on a derived clock is reported unless all it samples comes from
// registers on the very same net.

class TimingAudit final {
    // TYPES
    enum class Kind : uint8_t {
        COMB,  // Runs when what it reads changes
        REGISTER,  // What a process does on an event of its clocks
        ASYNC,  // What the same process does without one
        PIN  // An association that adds no delta
    };
    //! A statement of a module, or a port association with an expression
    struct Block final {
        Kind kind = Kind::COMB;
        AstNode* nodep = nullptr;  // The statement
        std::vector<AstVar*> clockps;  // Clocks of a register
        std::vector<VIntervalSet<uint64_t>> clockRanges;  // Bits of each of clockps
        std::vector<AstVar*> readps;  // What it reads, without the edges of its clocks
        std::vector<AstVar*> writeps;  // What it drives
        std::vector<VIntervalSet<uint64_t>> readRanges;  // Bits of each of readps
        std::vector<VIntervalSet<uint64_t>> writeRanges;  // Bits of each of writeps
        uint64_t readBits = 0;  // Bits it reads, as far as known
        void addRead(AstVar* varp, const VIntervalSet<uint64_t>& bits) {
            readps.push_back(varp);
            readRanges.push_back(bits);
        }
        void addWrite(AstVar* varp, const VIntervalSet<uint64_t>& bits) {
            writeps.push_back(varp);
            writeRanges.push_back(bits);
        }
        void remove(const std::function<bool(AstVar*)>& f) {
            const Block old = std::move(*this);
            *this = Block{};
            kind = old.kind;
            nodep = old.nodep;
            clockps = old.clockps;
            readBits = old.readBits;
            for (std::size_t i = 0; i < old.readps.size(); ++i) {
                if (!f(old.readps[i])) addRead(old.readps[i], old.readRanges[i]);
            }
            for (std::size_t i = 0; i < old.writeps.size(); ++i) {
                if (!f(old.writeps[i])) addWrite(old.writeps[i], old.writeRanges[i]);
            }
        }
    };
    struct Port final {
        AstNodeModule* modp;  // Module of the instance
        std::vector<std::pair<AstVar*, AstVar*>> sameps;  // Ports that are a signal of the parent
        std::vector<std::pair<AstVar*, Block>> pins;  // Ports with another actual
        std::string name;  // Name of the instance
    };
    //! What drives bits of a signal does to its other drivers. One that is always an 'H', an 'L'
    //! or a 'Z' does nothing.
    struct Strength final {
        VIntervalSet<uint64_t> held;  // Never released
        VIntervalSet<uint64_t> released;  // By some value, but not by all of them
        void add(const Strength& that) {
            held.add(that.held);
            released = released.minus(that.held);
            released.add(that.released.minus(held));
        }
    };
    //! Statements or instances that drive bits of a signal
    struct Driver final {
        std::set<const AstNode*> nodeps;
        VIntervalSet<uint64_t> bits;
    };
    //! Where the bits that a process, statement or input port drives get their values from
    struct Origin final {
        V3Graph graph;
        const BitFlow::Constants constants{new V3GraphVertex{&graph}, new V3GraphVertex{&graph}};
        std::map<std::pair<AstVar*, uint64_t>, V3GraphVertex*> sourceps;
        std::unordered_map<const V3GraphVertex*, std::pair<AstVar*, uint64_t>> sources;
        std::unique_ptr<BitFlow> flowp;
        std::vector<V3GraphVertex*> portps;  // The bits of a port
        bool pull = false;
        bool followed = true;
        bool highZ = false;  // A 'Z' anywhere may be for any bit
    };
    struct Module final {
        std::vector<Block> blocks;  // Statements that drive something
        std::vector<Port> instances;  // Instances of modules of this frontend
        std::vector<AstVar*> outsideps;  // Input ports, and signals timed statements drive
        // Signals of packages, and the bits that the statements of the module drive
        std::vector<std::pair<AstVar*, Driver>> packageDrives;
    };
    //! What one process, statement or instance does to a shared variable
    struct Use final {
        bool writes = false;
        bool indexed = true;  // Every access is at an index that is not known before run time
    };
    //! A block of one instance, with its signals replaced by nets
    struct Node final {
        const Block* blockp;
        int instance;  // Index of the instance
        std::vector<int> clocks;
        std::vector<int> reads;
        std::vector<int> writes;
        std::vector<std::pair<int, VIntervalSet<uint64_t>>> readRanges;
        std::vector<std::pair<int, VIntervalSet<uint64_t>>> writeRanges;
    };
    //! When a net may change in a time step
    struct Arrival final {
        std::map<int, int> depths;  // Net of a clock or input that starts it -> deltas since
        bool pulses = false;  // It may change more than once
        void add(const Arrival& that, int delta) {
            for (const auto& entry : that.depths) {
                const auto pair = depths.emplace(entry.first, entry.second + delta);
                if (!pair.second && pair.first->second != entry.second + delta) pulses = true;
            }
        }
        //! Add what other inputs of the same logic do. The logic settles at once if they change
        //! together, and also if one of them only follows some of the sources. Sources that change
        //! in the same time step do so in the same delta cycle.
        void join(const Arrival& that, int delta) {
            const auto within = [](const Arrival& a, const Arrival& b) {
                return std::all_of(a.depths.begin(), a.depths.end(), [&](const auto& entry) {
                    return b.depths.count(entry.first) != 0;
                });
            };
            const auto together = [&]() {
                std::set<int> all;
                for (const auto& entry : depths) all.insert(entry.second);
                for (const auto& entry : that.depths) all.insert(entry.second + delta);
                return all.size() < 2;
            };
            if (that.pulses || (!within(*this, that) && !within(that, *this) && !together())) {
                pulses = true;
            }
            add(that, delta);
        }
    };

    // STATE
    const Design& m_design;  // What the lowering found
    const std::unordered_set<const AstNode*>* const m_latepsp;  // Only see findLate for these
    std::map<std::string, AstNodeModule*> m_moduleps;  // Modules of this frontend by name
    std::unordered_map<const AstVar*, AstNodeModule*> m_ownerps;  // Module declaring a variable
    std::unordered_map<AstNodeModule*, Module> m_modules;  // Summary of each module
    std::vector<int> m_parent;  // Union-find of the nets
    std::vector<AstVar*> m_varps;  // A variable of each net
    std::vector<bool> m_outside;  // The net changes from outside the design, or by time
    std::map<std::pair<int, AstVar*>, int> m_nets;  // Net of a variable of an instance
    std::vector<Node> m_nodes;  // Blocks of all instances
    std::vector<std::pair<int, int>> m_inouts;  // Nets of inout ports in m_nodes, and of actuals
    int m_instances = 0;  // Number of instances so far
    // Bits of each package signal that an instance drives
    std::unordered_map<const AstVar*, std::vector<Driver>> m_packageDrives;
    std::unordered_map<const AstVar*, std::vector<Driver>> m_drives;  // Of each signal
    std::unordered_map<const AstVar*, VIntervalSet<uint64_t>> m_initiallyHeld;
    // Instances that strengths are asked for, each by that around it and its cell -> number. All
    // instances of a module together are number 0.
    std::map<std::pair<int, const AstCell*>, int> m_places;
    std::vector<std::pair<int, const AstCell*>> m_placeKeys{{0, nullptr}};
    std::map<std::pair<int, const AstVar*>, Strength> m_strengths;  // See strengthOf()
    std::map<std::pair<int, const AstVar*>, Strength> m_actuals;  // See strengthOfActual()
    std::unordered_map<const AstNode*, std::unique_ptr<Origin>> m_origins;
    // Cells that instantiate a module, null for one that is a top or in Verilog
    std::unordered_map<const AstNodeModule*, std::vector<const AstCell*>> m_cellps;
    std::vector<AstVar*> m_drivenps;  // Keys of m_drives in the order of the source
    std::vector<std::string> m_names;  // Hierarchical name of each instance, empty for a top
    // Statement and text of each report -> the instance of each time
    std::map<std::pair<const AstNode*, std::string>, std::vector<int>> m_reports;
    std::vector<std::pair<const AstNode*, std::string>> m_reportOrder;  // Keys of m_reports
    std::vector<std::vector<int>> m_drivers;  // Nodes driving each net
    std::vector<std::vector<int>> m_readers;  // Nodes reading each net
    std::vector<Arrival> m_arrivals;  // Of each net
    std::vector<uint8_t> m_state;  // Of each net while finding m_arrivals
    std::unordered_map<const AstVar*, AstNodeExpr*> m_initialps;  // Declared initial values
    std::map<int, AstConst*> m_settledps;  // See settled(). Owned.
    std::map<std::pair<int, int>, bool> m_startsSettled;  // See startsSettled(), by node and net
    std::set<int> m_startups;  // Nets without anything to report about them in auditStartup()
    std::unordered_set<const AstNodeModule*> m_foreignps;  // Verilog modules it has reported

    // METHODS
    int find(int net) {
        while (m_parent[net] != net) {
            m_parent[net] = m_parent[m_parent[net]];
            net = m_parent[net];
        }
        return net;
    }
    int net(int instance, AstNodeModule* modp, AstVar* varp) {
        const auto it = m_ownerps.find(varp);
        if (it == m_ownerps.end() || it->second != modp) instance = -1;  // Package signal
        const auto pair = m_nets.emplace(std::make_pair(instance, varp), m_parent.size());
        if (pair.second) {
            m_parent.push_back(m_parent.size());
            m_varps.push_back(varp);
            m_outside.push_back(false);
        }
        return find(pair.first->second);
    }

    //! Collect what statements read and drive
    static void addRefs(Block& block, AstNode* stmtsp) {
        stmtsp->foreachAndNext([&](AstVarRef* refp) {
            if (refp->varp()->isParam()) return;
            bool exact = false;
            const VIntervalSet<uint64_t> bits = refBits(refp, exact);
            if (refp->access().isWriteOrRW()) block.addWrite(refp->varp(), bits);
            if (refp->access().isReadOrRW()) {
                block.addRead(refp->varp(), bits);
                int lsb = 0;
                int width = 0;
                selectedBits(refp, lsb, width);
                block.readBits += std::max(width, 1);
            }
        });
    }
    static bool isTimed(AstNode* nodep) {
        return nodep->exists([](const AstNode* subp) {
            return VN_IS(subp, Delay) || VN_IS(subp, EventControl) || VN_IS(subp, Wait);
        });
    }
    static void addOutside(Module& module, AstNode* nodep) {
        nodep->foreach([&](const AstVarRef* refp) {
            if (refp->access().isWriteOrRW()) module.outsideps.push_back(refp->varp());
        });
    }
    static VIntervalSet<uint64_t> bitsOf(const Design::SignalUse& use) {
        const uint64_t lsb = use.lsb;
        return {lsb, lsb + std::max(use.width, 1)};
    }
    static Block makeBlock(Kind kind, AstNode* nodep, const std::vector<Design::SignalUse>& reads,
                           const std::vector<Design::SignalUse>& writes) {
        Block block;
        block.kind = kind;
        block.nodep = nodep;
        for (const Design::SignalUse& use : reads) {
            block.addRead(use.varp, bitsOf(use));
            block.readBits += std::max(use.width, 1);
        }
        for (const Design::SignalUse& use : writes) block.addWrite(use.varp, bitsOf(use));
        return block;
    }
    void addAlways(Module& module, AstAlways* alwaysp) {
        const auto it = m_design.processes.find(alwaysp);
        const bool logic
            = alwaysp->keyword() == VAlwaysKwd::CONT_ASSIGN
              || (it != m_design.processes.end() && it->second.kind == Design::ProcessInfo::LOGIC);
        if (logic) {
            Block block;
            block.nodep = alwaysp;
            addRefs(block, alwaysp->stmtsp());
            if (it != m_design.processes.end()) {
                if (it->second.kind == Design::ProcessInfo::ASSOCIATION) {
                    block.kind = Kind::PIN;
                } else if (!m_latepsp) {
                    auditBody(alwaysp);
                }
            }
            if (!block.writeps.empty()) module.blocks.push_back(std::move(block));
            return;
        }
        UASSERT_OBJ(it != m_design.processes.end(), alwaysp,
                    "Block is not classified, so it is not part of the audit");
        if (it->second.kind == Design::ProcessInfo::OTHER) {
            addOutside(module, alwaysp);
            return;
        }
        const Design::ProcessInfo& info = it->second;
        module.blocks.push_back(makeBlock(Kind::REGISTER, alwaysp, info.reads, info.writes));
        for (const Design::SignalUse& use : info.clocks) {
            module.blocks.back().clockps.push_back(use.varp);
            module.blocks.back().clockRanges.push_back(bitsOf(use));
        }
        if (info.asyncWrites.empty()) return;
        module.blocks.push_back(
            makeBlock(Kind::ASYNC, alwaysp, info.asyncReads, info.asyncWrites));
    }
    //! Report a process without a clock that is not a function of what it reads
    static void auditBody(AstAlways* alwaysp) {
        const BodyVisitor body{alwaysp->stmtsp(), true};
        if (!body.isFollowed()) {
            alwaysp->v3warn(VHDLUNCHECKED,
                            "Process without a clock holds statements that the audit"
                            " cannot follow");
        } else if (const AstVar* const latchp = body.latchp()) {
            alwaysp->v3warn(VHDLAUDIT,
                            "Process without a clock does not assign "
                                << sourceName(latchp)
                                << " on every path, which infers a latch; give it a value"
                                   " at the start of the process");
        } else if (const AstVar* const storagep = body.storagep()) {
            alwaysp->v3warn(VHDLAUDIT, "Process without a clock reads variable "
                                           << sourceName(storagep)
                                           << " before assigning it, so it keeps a value; give it"
                                              " one at the start of the process");
        }
    }
    //! One direction of a pin: from the port to the actual if 'out', which an inout port has too
    static Block pinBlock(AstPin* pinp, bool out) {
        Block block;
        block.kind = Kind::PIN;
        block.nodep = pinp;
        pinp->exprp()->foreach([&](AstVarRef* refp) {
            if (refp->varp()->isParam()) return;
            int lsb = 0;
            int width = 0;
            const bool exact = selectedBits(refp, lsb, width);
            block.readBits += width;
            bool same = false;
            const VIntervalSet<uint64_t> bits = refBits(refp, same);
            // An index is read in either direction
            if (out && refp->access().isWriteOrRW()) {
                block.addWrite(refp->varp(), bits);
            } else {
                block.addRead(refp->varp(), bits);
            }
            if (!exact) block.readBits += 2;
        });
        return block;
    }
    void addCell(Module& module, AstCell* cellp) {
        const auto it = m_moduleps.find(cellp->modName());
        Port port{it == m_moduleps.end() ? nullptr : it->second, {}, {}, cellp->prettyName()};
        bool known = port.modp;
        for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            AstVar* const portp = pinp->modVarp();
            if (!portp) known = false;
            if (!portp || !pinp->exprp()) continue;
            const AstVarRef* const refp = VN_CAST(pinp->exprp(), VarRef);
            if (refp && refp->varp()->width() == portp->width()) {
                port.sameps.emplace_back(portp, refp->varp());
                continue;
            }
            if (portp->isWritable()) port.pins.emplace_back(portp, pinBlock(pinp, true));
            if (portp->isNonOutput()) port.pins.emplace_back(portp, pinBlock(pinp, false));
        }
        if (port.modp) m_cellps[port.modp].push_back(cellp);
        if (!known) {
            if (m_latepsp) return;
            cellp->v3warn(VHDLUNCHECKED, "Instance "
                                             << cellp->prettyNameQ()
                                             << " of a module in another language is not part"
                                                " of the audit");
            return;
        }
        module.instances.push_back(std::move(port));
    }
    //! A Verilog module may change what it drives at any time
    void addForeign(Module& module, const Design::Foreign& foreign) {
        for (AstNode* nodep = foreign.standInp->stmtsp(); nodep; nodep = nodep->nextp()) {
            AstVar* const varp = VN_CAST(nodep, Var);
            if (!varp) continue;
            m_ownerps[varp] = foreign.standInp;
            if (varp->isWritable()) module.outsideps.push_back(varp);
        }
        if (m_latepsp || !m_foreignps.insert(foreign.modp).second) return;
        foreign.flp->v3warn(VHDLUNCHECKED,
                            "The audit does not follow signals through Verilog module '"
                                << foreign.name << "': what it drives may change at any time");
    }
    void collect(AstNodeModule* modp) {
        Module& module = m_modules[modp];
        const auto foreignIt = m_design.foreigns.find(modp->name());
        if (foreignIt != m_design.foreigns.end()) {
            addForeign(module, foreignIt->second);
            return;
        }
        // Statements that drive each bit of a signal, and that use each variable
        std::unordered_map<AstVar*, std::vector<Driver>> drives;
        std::unordered_map<AstVar*, std::map<const AstNode*, Use>> users;
        const auto addUsers = [&](AstNode* nodep) {
            nodep->foreach([&](AstVarRef* refp) {
                bool exact = false;
                refBits(refp, exact);
                Use& use = users[refp->varp()][nodep];
                use.writes |= refp->access().isWriteOrRW();
                use.indexed &= !exact;
            });
        };
        std::unordered_set<AstVar*> immediateps;  // Assigned in a process at once
        std::unordered_set<AstVar*> temporaryps;  // Assigned at once
        for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            if (AstVar* const varp = VN_CAST(nodep, Var)) {
                m_ownerps[varp] = modp;
                continue;
            }
            if (AstCell* const cellp = VN_CAST(nodep, Cell)) {
                addCell(module, cellp);
                addUsers(nodep);
                for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
                    if (!pinp->exprp() || !pinp->modVarp() || !pinp->modVarp()->isWritable()) {
                        continue;
                    }
                    pinp->exprp()->foreach([&](AstVarRef* refp) {
                        bool exact = false;
                        if (refp->access().isWriteOrRW()) {
                            addDrive(drives[refp->varp()], pinp, refBits(refp, exact));
                        }
                    });
                }
                continue;
            }
            if (const AstInitialStatic* const initp = VN_CAST(nodep, InitialStatic)) {
                const AstNodeAssign* const assignp = VN_CAST(initp->stmtsp(), NodeAssign);
                const AstVarRef* const refp = assignp ? VN_CAST(assignp->lhsp(), VarRef) : nullptr;
                if (refp) m_initialps.emplace(refp->varp(), assignp->rhsp());
                continue;
            }
            AstAlways* const alwaysp = VN_CAST(nodep, Always);
            if (!alwaysp && !VN_IS(nodep, Initial) && !VN_IS(nodep, NodeAssign)) continue;
            nodep->foreach([&](AstNodeAssign* assignp) {
                assignp->lhsp()->foreach([&](AstVarRef* refp) {
                    if (!refp->access().isWriteOrRW()) return;
                    if (VN_IS(assignp, Assign)) temporaryps.insert(refp->varp());
                    if (VN_IS(assignp, Assign) && alwaysp
                        && alwaysp->keyword() != VAlwaysKwd::CONT_ASSIGN) {
                        immediateps.insert(refp->varp());
                    } else if (!VN_IS(nodep, Initial) || isTimed(nodep)) {
                        bool exact = false;
                        addDrive(drives[refp->varp()], nodep, refBits(refp, exact));
                    }
                });
            });
            addUsers(nodep);
            if (alwaysp) {
                addAlways(module, alwaysp);
            } else if (VN_IS(nodep, Initial)) {
                if (isTimed(nodep)) addOutside(module, nodep);
            } else {
                Block block;
                block.nodep = nodep;
                for (AstNode* const childp : {nodep->op1p(), nodep->op2p()}) {
                    if (childp) addRefs(block, childp);
                }
                module.blocks.push_back(std::move(block));
            }
        }
        // What stays within one run of a block connects nothing
        for (Block& block : module.blocks) {
            if (block.kind != Kind::COMB) continue;
            block.remove([&](AstVar* varp) {
                return temporaryps.count(varp) && users[varp].size() < 2 && !varp->isIO();
            });
        }
        if (m_latepsp) return;
        for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            AstVar* const varp = VN_CAST(nodep, Var);
            if (varp && immediateps.count(varp)) auditShared(module, varp, users[varp]);
        }
        for (auto& entry : drives) {
            if (immediateps.count(entry.first)) continue;
            const auto it = m_ownerps.find(entry.first);
            if (it == m_ownerps.end() || it->second != modp) {
                Driver sum;
                for (const Driver& driver : entry.second) {
                    sum.nodeps.insert(driver.nodeps.begin(), driver.nodeps.end());
                    sum.bits.add(driver.bits);
                }
                module.packageDrives.emplace_back(entry.first, std::move(sum));
            }
            m_drives[entry.first] = std::move(entry.second);
        }
        for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            AstVar* const varp = VN_CAST(nodep, Var);
            if (varp && m_drives.count(varp)) m_drivenps.push_back(varp);
        }
    }
    static void addDrive(std::vector<Driver>& drivers, const AstNode* nodep,
                         const VIntervalSet<uint64_t>& bits) {
        if (drivers.empty() || !drivers.back().nodeps.count(nodep)) {
            drivers.push_back({{nodep}, {}});
        }
        drivers.back().bits.add(bits);
    }
    //! Report a variable if the order of two processes may matter. A memory may have a port for
    //! each clock, and what it does when both use one word at once is up to the user.
    static void auditShared(const Module& module, AstVar* varp,
                            const std::map<const AstNode*, Use>& users) {
        std::map<const AstNode*, std::set<const AstVar*>> clockps;
        for (const Block& block : module.blocks) {
            if (!users.count(block.nodep)) continue;
            std::set<const AstVar*>& ownps = clockps[block.nodep];
            if (block.kind == Kind::REGISTER) {
                ownps.insert(block.clockps.begin(), block.clockps.end());
            } else if (std::count(block.readps.begin(), block.readps.end(), varp)
                       || std::count(block.writeps.begin(), block.writeps.end(), varp)) {
                ownps.insert(nullptr);  // Not only at an edge
            }
        }
        const auto apart = [&](const std::pair<const AstNode* const, Use>& a,
                               const std::pair<const AstNode* const, Use>& b) {
            const std::set<const AstVar*>& aps = clockps[a.first];
            const std::set<const AstVar*>& bps = clockps[b.first];
            return a.second.indexed && b.second.indexed && !aps.empty() && !bps.empty()
                   && !aps.count(nullptr) && !bps.count(nullptr)
                   && std::none_of(aps.begin(), aps.end(),
                                   [&](const AstVar* clockp) { return bps.count(clockp); });
        };
        for (auto it = users.begin(); it != users.end(); ++it) {
            for (auto otherIt = users.begin(); otherIt != it; ++otherIt) {
                if ((!it->second.writes && !otherIt->second.writes) || apart(*it, *otherIt)) {
                    continue;
                }
                varp->v3warn(VHDLAUDIT, "Shared variable "
                                            << sourceName(varp)
                                            << " is used by several processes, whose order VHDL"
                                               " does not define; use a signal");
                return;
            }
        }
    }
    static bool overlaps(const VIntervalSet<uint64_t>& a, const VIntervalSet<uint64_t>& b) {
        return !(a.minus(b) == a);
    }
    //! The bits that are no 'Z' in the initial value of a variable or of a signal without a
    //! driver, which is what a read gives.
    const VIntervalSet<uint64_t>& initiallyHeld(const AstVar* varp) {
        const auto pair = m_initiallyHeld.emplace(varp, VIntervalSet<uint64_t>{});
        VIntervalSet<uint64_t>& result = pair.first->second;
        if (!pair.second) return result;
        const uint64_t width = std::max(varp->width(), 1);
        AstConst* const constp = initial(varp);
        if (!constp) {
            result.add({0, width});
            return result;
        }
        for (uint64_t bit = 0; bit < width; ++bit) {
            if (!constp->num().bitIsZ(bit)) result.add({bit, bit + 1});
        }
        constp->deleteTree();
        return result;
    }
    int placeOf(int outer, const AstCell* cellp) {
        const auto pair
            = m_places.emplace(std::make_pair(outer, cellp), static_cast<int>(m_placeKeys.size()));
        if (pair.second) m_placeKeys.push_back(pair.first->first);
        return pair.first->second;
    }
    //! How strongly a port association in some place drives a signal, as the drivers of the port
    //! do
    Strength strengthOf(AstPin* pinp, const AstVar* varp, int place) {
        Strength result;
        const AstNode* cellp = pinp;
        while (!VN_IS(cellp, Cell)) cellp = cellp->backp();
        const Strength& port = strengthOf(pinp->modVarp(), placeOf(place, VN_AS(cellp, Cell)));
        const uint64_t width = std::max(pinp->modVarp()->width(), 1);
        pinp->exprp()->foreach([&](AstVarRef* refp) {
            if (refp->varp() != varp || !refp->access().isWriteOrRW()) return;
            int lsb = 0;
            int bits = 0;
            const bool same = selectedBits(refp, lsb, bits) && static_cast<uint64_t>(bits) == width
                              && VN_AS(pinp->exprp(), NodeExpr)->baseFromp(true) == refp;
            const auto shifted = [&](const VIntervalSet<uint64_t>& from) {
                VIntervalSet<uint64_t> to;
                from.foreach([&](uint64_t lo, uint64_t hi) {
                    if (same) {
                        to.add({lsb + lo, lsb + hi});
                    } else {  // Any of these
                        to.add({static_cast<uint64_t>(lsb),
                                static_cast<uint64_t>(lsb) + std::max(bits, 1)});
                    }
                });
                return to;
            };
            result.add({shifted(port.held), shifted(port.released)});
        });
        return result;
    }
    //! The actual of a pin, or else a process or statement, for all that it drives
    const Origin& originOf(AstNode* nodep) {
        std::unique_ptr<Origin>& originp = m_origins[nodep];
        if (originp) return *originp;
        originp.reset(new Origin);
        Origin& origin = *originp;
        const auto source = [this, &origin](AstVar* readp, uint64_t bit) -> V3GraphVertex* {
            if (!m_drives.count(readp) && !readp->isNonOutput()) {
                const bool held = overlaps({bit, bit + 1}, initiallyHeld(readp));
                return held ? origin.constants.valuep : origin.constants.highZp;
            }
            V3GraphVertex*& vtxp = origin.sourceps[{readp, bit}];
            if (!vtxp) origin.sources[vtxp = new V3GraphVertex{&origin.graph}] = {readp, bit};
            return vtxp;
        };
        origin.flowp.reset(new BitFlow{origin.graph, source, origin.constants});
        if (AstPin* const pinp = VN_CAST(nodep, Pin)) {
            const uint64_t width = std::max(pinp->modVarp()->width(), 1);
            for (uint64_t bit = 0; bit < width; ++bit) {
                origin.portps.push_back(new V3GraphVertex{&origin.graph});
            }
            origin.flowp->addActual(
                VN_AS(pinp->exprp(), NodeExpr), [&](uint64_t bit) { return origin.portps[bit]; },
                width);
            return origin;
        }
        origin.pull
            = nodep->exists([&](const AstNode* partp) { return m_design.pulls.count(partp); });
        if (origin.pull) return origin;
        origin.followed = origin.flowp->addBlock(nodep);
        origin.highZ = !origin.followed && nodep->exists([](const AstNode* partp) {
            const AstConst* const constp = VN_CAST(partp, Const);
            return VN_IS(partp, BufIf1) || (constp && constp->num().hasZ());
        });
        return origin;
    }
    //! What a bit does that gets one of these values, by following them to where they come from
    void addBit(Strength& result, const Origin& origin, int place, uint64_t bit,
                std::vector<const V3GraphVertex*> todo) {
        bool value = !origin.followed;
        bool released = origin.highZ;
        std::unordered_set<const V3GraphVertex*> seen{todo.begin(), todo.end()};
        while (!todo.empty() && !(value && released)) {
            const V3GraphVertex* const vtxp = todo.back();
            todo.pop_back();
            value |= vtxp == origin.constants.valuep;
            released |= vtxp == origin.constants.highZp;
            const auto it = origin.sources.find(vtxp);
            if (it != origin.sources.end()) {
                // A copy of a signal passes a 'Z' on
                AstVar* const readp = it->second.first;
                const Strength& from = m_drives.count(readp) ? strengthOf(readp, place)
                                                             : strengthOfActual(readp, place);
                const VIntervalSet<uint64_t> fromBit{it->second.second, it->second.second + 1};
                const bool held = overlaps(fromBit, from.held);
                value |= held || overlaps(fromBit, from.released);
                released |= !held;
            }
            for (const V3GraphEdge& edge : vtxp->inEdges()) {
                if (edge.weight() == BitFlow::COPIES && seen.insert(edge.fromp()).second) {
                    todo.push_back(edge.fromp());
                }
            }
        }
        if (value || !released) (released ? result.released : result.held).add({bit, bit + 1});
    }
    //! How strongly a process, statement or instance in some place drives the bits of a signal
    Strength strengthOfDriver(const AstNode* nodep, AstVar* varp, int place) {
        AstNode* const driverp = const_cast<AstNode*>(nodep);
        if (AstPin* const pinp = VN_CAST(driverp, Pin)) return strengthOf(pinp, varp, place);
        Strength result;
        const Origin& origin = originOf(driverp);
        if (origin.pull) return result;
        std::map<uint64_t, std::vector<const V3GraphVertex*>> values;
        origin.flowp->foreachValue(
            varp, [&](uint64_t bit, V3GraphVertex* vtxp) { values[bit].push_back(vtxp); });
        for (const auto& entry : values) {
            addBit(result, origin, place, entry.first, entry.second);
        }
        return result;
    }
    //! That of all drivers of a signal together, as far as it is known
    const Strength& strengthOf(AstVar* varp, int place) {
        const auto pair = m_strengths.emplace(std::make_pair(place, varp), Strength{});
        if (!pair.second) return pair.first->second;
        Strength result;
        const auto it = m_drives.find(varp);
        if (it != m_drives.end()) {
            for (const Driver& driver : it->second) {
                for (const AstNode* const nodep : driver.nodeps) {
                    result.add(strengthOfDriver(nodep, varp, place));
                }
            }
        }
        return pair.first->second = std::move(result);
    }
    //! That of what an instance connects to an input port, which passes a 'Z' on like a copy
    const Strength& strengthOfActual(AstVar* portp, int place) {
        const auto pair = m_actuals.emplace(std::make_pair(place, portp), Strength{});
        if (!pair.second) return pair.first->second;
        const std::pair<int, const AstCell*> key = m_placeKeys[place];
        Strength result;
        for (const AstCell* const cellp :
             place ? std::vector<const AstCell*>{key.second} : m_cellps[m_ownerps.at(portp)]) {
            AstPin* pinp = cellp ? cellp->pinsp() : nullptr;
            while (pinp && pinp->modVarp() != portp) pinp = VN_AS(pinp->nextp(), Pin);
            if (!pinp || !pinp->exprp()) {
                result.held.add({0, static_cast<uint64_t>(std::max(portp->width(), 1))});
                continue;
            }
            const Origin& origin = originOf(pinp);
            Strength actual;
            for (std::size_t bit = 0; bit < origin.portps.size(); ++bit) {
                addBit(actual, origin, key.first, bit, {origin.portps[bit]});
            }
            result.add(actual);
        }
        return pair.first->second = std::move(result);
    }
    //! Report a signal if several drivers share a bit, and one of them never releases it
    void auditDrivers(AstVar* varp, const std::vector<Driver>& drivers) {
        VIntervalSet<uint64_t> seen;
        if (std::none_of(drivers.begin(), drivers.end(), [&](const Driver& driver) {
                const bool shared = overlaps(driver.bits, seen);
                seen.add(driver.bits);
                return shared;
            })) {
            return;
        }
        Strength others;
        for (const Driver& driver : drivers) {
            Strength own;
            for (const AstNode* const nodep : driver.nodeps) {
                own.add(strengthOfDriver(nodep, varp, 0));
            }
            if (overlaps(own.held, others.held) || overlaps(own.held, others.released)
                || overlaps(own.released, others.held)) {
                varp->v3warn(VHDLAUDIT, "Signal " << sourceName(varp)
                                                  << " has several drivers; drive it in one"
                                                     " process or statement");
                return;
            }
            others.add(own);
        }
    }

    //! Keep the bits of each net before the nets of a node are sorted
    static void addRanges(Node& node) {
        for (std::size_t i = 0; i < node.reads.size(); ++i) {
            node.readRanges.emplace_back(node.reads[i], node.blockp->readRanges[i]);
        }
        for (std::size_t i = 0; i < node.writes.size(); ++i) {
            node.writeRanges.emplace_back(node.writes[i], node.blockp->writeRanges[i]);
        }
    }

    //! Add the blocks of an instance, whose ports are already joined to those of its parent
    void addInstance(AstNodeModule* modp, const std::string& name, int depth) {
        const int instance = m_instances++;
        m_names.push_back(name);
        const Module& module = m_modules[modp];
        const auto nets = [&](const std::vector<AstVar*>& varps) {
            std::vector<int> result;
            result.reserve(varps.size());
            for (AstVar* const varp : varps) result.push_back(net(instance, modp, varp));
            return result;
        };
        for (AstVar* const varp : module.outsideps) m_outside[net(instance, modp, varp)] = true;
        for (const auto& drive : module.packageDrives) {
            m_packageDrives[drive.first].push_back(drive.second);
        }
        for (const Block& block : module.blocks) {
            m_nodes.push_back({&block,
                               instance,
                               nets(block.clockps),
                               nets(block.readps),
                               nets(block.writeps),
                               {},
                               {}});
            addRanges(m_nodes.back());
        }
        for (const Port& port : module.instances) {
            const int child = m_instances;  // The number addInstance gives it
            for (const auto& same : port.sameps) {
                const int outer = net(instance, modp, same.second);
                const int inner = net(child, port.modp, same.first);
                m_parent[inner] = outer;
                if (m_outside[inner]) m_outside[outer] = true;
            }
            for (const auto& pin : port.pins) {
                Node node{
                    &pin.second, instance, {}, nets(pin.second.readps), nets(pin.second.writeps),
                    {},          {}};
                addRanges(node);
                const int inner = net(child, port.modp, pin.first);
                const uint64_t width = std::max(pin.first->width(), 1);
                const bool out = !pin.second.writeps.empty();
                (out ? node.readRanges : node.writeRanges)
                    .emplace_back(inner, VIntervalSet<uint64_t>{0, width});
                (out ? node.reads : node.writes).push_back(inner);
                if (out && pin.first->isNonOutput()) {
                    for (const int outer : node.writes) m_inouts.emplace_back(inner, outer);
                }
                m_nodes.push_back(std::move(node));
            }
            if (depth < 1000) {
                addInstance(port.modp, (name.empty() ? "" : name + ".") + port.name, depth + 1);
            }
        }
    }

    bool isPrimary(int net) {
        // Something that adds no delta, and selects from a primary net, keeps it primary
        for (const int node : m_drivers[net]) {
            const Node& driver = m_nodes[node];
            if (driver.blockp->kind != Kind::PIN || driver.reads.size() != 1) return false;
            const int source = driver.reads[0];
            if (!m_drivers[source].empty()) return false;
        }
        return true;
    }
    bool isConstant(int net) const { return m_drivers[net].empty() && !m_outside[net]; }

    const Arrival& arrival(int net) {
        Arrival& result = m_arrivals[net];
        if (m_state[net] == 2) return result;
        if (m_state[net] == 1) {  // A loop
            result.pulses = true;
            return result;
        }
        m_state[net] = 1;
        std::map<const AstNode*, Arrival> found;  // By statement that drives the net
        if (m_outside[net]) found[nullptr].depths.emplace(net, 0);
        for (const int index : m_drivers[net]) {
            const Node& node = m_nodes[index];
            Arrival& own = found[node.blockp->nodep];
            // The parts of a register that a clock and an asynchronous control update each
            // change once
            if (node.blockp->kind == Kind::REGISTER) {
                for (const int clock : node.clocks) own.add(arrival(clock), 1);
                if (node.clocks.size() > 1) own.pulses = true;
            } else if (node.blockp->kind == Kind::ASYNC) {
                for (const int read : node.reads) {
                    if (read != net) own.add(arrival(read), 1);
                }
            } else {
                const Arrival inputs = joined(node);
                own.add(inputs, node.blockp->kind == Kind::COMB);
                if (inputs.pulses) own.pulses = true;
            }
        }
        Arrival sum;
        for (const auto& entry : found) sum.join(entry.second, 0);
        if (m_arrivals[net].pulses) sum.pulses = true;
        m_state[net] = 2;
        m_arrivals[net] = std::move(sum);
        return m_arrivals[net];
    }
    //! When the inputs of a node change
    Arrival joined(const Node& node) {
        Arrival result;
        for (const int read : node.reads) {
            if (!isConstant(read)) result.join(arrival(read), 0);
        }
        return result;
    }

    //! Mark each net that logic without a clock computes from a marked one
    void spread(std::vector<bool>& marked, std::vector<int> todo) {
        while (!todo.empty()) {
            const int from = todo.back();
            todo.pop_back();
            for (const int index : m_readers[from]) {
                const Node& node = m_nodes[index];
                if (node.blockp->kind == Kind::REGISTER) continue;
                for (const int to : node.writes) {
                    if (marked[to]) continue;
                    marked[to] = true;
                    todo.push_back(to);
                }
            }
        }
    }
    //! Report a statement once, however many instances it has
    void report(const Node& node, const std::string& message) {
        const auto key = std::make_pair(static_cast<const AstNode*>(node.blockp->nodep), message);
        std::vector<int>& instances = m_reports[key];
        if (instances.empty()) m_reportOrder.push_back(key);
        instances.push_back(node.instance);
    }
    void flushReports() {
        for (const auto& key : m_reportOrder) {
            const std::vector<int>& instances = m_reports.at(key);
            const std::string& first = m_names[instances[0]];
            std::string text = key.second;
            if (!first.empty()) {
                // Several registers of one instance may have the same
                const std::size_t count = std::set<int>{instances.begin(), instances.end()}.size();
                text += "; in instance '" + first + "'";
                if (count > 1) text += " and " + std::to_string(count - 1) + " more";
            }
            key.first->v3warn(VHDLCLOCK, text);
        }
    }
    std::string name(int net) const { return sourceName(m_varps[net]); }

    //! The initial value of a signal, null if it is not known. It is X where the signal starts as
    //! 'U', which is no level of a clock.
    AstConst* initial(const AstVar* varp) const {
        const auto it = m_initialps.find(varp);
        if (it != m_initialps.end()) return Lowering::foldStatic(it->second);
        const auto droppedIt = m_design.droppedInitials.find(varp);
        if (droppedIt != m_design.droppedInitials.end()) {
            return droppedIt->second ? new AstConst{varp->fileline(), *droppedIt->second}
                                     : nullptr;
        }
        const auto typeIt = m_design.signalTypes.find(varp);
        if (typeIt != m_design.signalTypes.end()) {
            return makeStartValue(varp->fileline(), *typeIt->second);
        }
        V3Number num{varp->fileline(), varp->width(), 0u};
        num.setAllBitsX();
        return new AstConst{varp->fileline(), num};
    }
    static bool isLogic(const Node& node) {
        return node.blockp->kind == Kind::COMB || node.blockp->kind == Kind::PIN;
    }
    //! The variable by which a node drives a net
    const AstVar* written(const Node& node, int net) {
        for (std::size_t i = 0; i < node.blockp->writeps.size(); ++i) {
            if (find(node.writeRanges[i].first) == net) return node.blockp->writeps[i];
        }
        return m_varps[net];  // A port, of the instance that a pin belongs to
    }
    //! The value a net gets from the initial values before anything changes, null if unknown
    AstConst* settled(int net) {
        const auto pair = m_settledps.emplace(net, nullptr);
        if (!pair.second) return pair.first->second;  // Which is null on a loop
        AstConst* valuep = nullptr;
        std::set<const AstNode*> driverps;
        for (const int index : m_drivers[net]) driverps.insert(m_nodes[index].blockp->nodep);
        if (driverps.empty()) {
            if (!m_outside[net]) valuep = initial(m_varps[net]);
        } else if (driverps.size() == 1 && !m_outside[net]) {
            const Node& node = m_nodes[m_drivers[net][0]];
            valuep = isLogic(node) ? computed(node, net) : initial(written(node, net));
            if (valuep && valuep->width() != m_varps[net]->width()) {  // Drives a part
                VL_DO_CLEAR(valuep->deleteTree(), valuep = nullptr);
            }
        }
        m_settledps[net] = valuep;
        return valuep;
    }
    //! The value that logic without a clock drives a net with then, null if unknown
    AstConst* computed(const Node& node, int net) {
        std::map<const AstVar*, std::unique_ptr<AstConst, NodeDeleter>> temporaries;
        if (AstPin* const pinp = VN_CAST(node.blockp->nodep, Pin)) {
            if (pinp->modVarp()->isWritable()) return nullptr;
            return computed(node, VN_AS(pinp->exprp(), NodeExpr), temporaries);
        }
        AstAlways* const alwaysp = VN_CAST(node.blockp->nodep, Always);
        // The last assignment, which may come after those of variables that it reads
        for (AstNode* nodep = alwaysp ? alwaysp->stmtsp() : node.blockp->nodep; nodep;
             nodep = nodep->nextp()) {
            if (VN_IS(nodep, Comment)) continue;
            AstNodeAssign* const assignp = VN_CAST(nodep, NodeAssign);
            if (!assignp) return nullptr;
            AstConst* const valuep = computed(node, assignp->rhsp(), temporaries);
            if (!alwaysp) return valuep;
            std::unique_ptr<AstConst, NodeDeleter> ownerp{valuep};
            const AstVarRef* const refp = VN_CAST(assignp->lhsp()->baseFromp(true), VarRef);
            const bool driven = refp && refp->varp() == written(node, net);
            if (!assignp->nextp()) return driven ? ownerp.release() : nullptr;
            if (!valuep || driven || refp != assignp->lhsp() || !VN_IS(assignp, Assign)) {
                return nullptr;
            }
            temporaries[refp->varp()] = std::move(ownerp);
        }
        return nullptr;
    }
    //! The value of an expression in it, with the values of variables that it has assigned
    AstConst*
    computed(const Node& node, AstNodeExpr* valuep,
             const std::map<const AstVar*, std::unique_ptr<AstConst, NodeDeleter>>& temporaries) {
        // The holder lets the expression itself be a reference
        AstNodeExpr* const clonep = valuep->cloneTree(false);
        AstInitial* const holderp
            = new AstInitial{clonep->fileline(), new AstStmtExpr{clonep->fileline(), clonep}};
        std::vector<AstVarRef*> refps;
        holderp->foreach([&](AstVarRef* refp) { refps.push_back(refp); });
        bool known = true;
        for (AstVarRef* const refp : refps) {
            const auto ownIt = temporaries.find(refp->varp());
            const auto& readps = node.blockp->readps;
            const auto it = std::find(readps.begin(), readps.end(), refp->varp());
            const AstConst* const constp
                = ownIt != temporaries.end() ? ownIt->second.get()
                  : it == readps.end() ? nullptr
                                       : settled(find(node.readRanges[it - readps.begin()].first));
            // A net of an inout port may be wider than the port
            if (!constp || constp->width() != refp->varp()->width() || constp->num().isAnyXZ()) {
                known = false;
                break;
            }
            refp->replaceWith(const_cast<AstConst*>(constp)->cloneTree(false));
            VL_DO_DANGLING(refp->deleteTree(), refp);
        }
        AstConst* const resultp
            = known ? Lowering::foldStatic(VN_AS(holderp->stmtsp(), StmtExpr)->exprp()) : nullptr;
        holderp->deleteTree();
        return resultp;
    }
    //! Whether the bits of a net that a node drives start with the values that it gives them, as
    //! far as they are no 'U'
    bool startsSettled(int index, int net) {
        const auto pair = m_startsSettled.emplace(std::make_pair(index, net), false);
        if (pair.second) pair.first->second = computeStartsSettled(m_nodes[index], net);
        return pair.first->second;
    }
    bool computeStartsSettled(const Node& node, int net) {
        AstConst* const initialp = initial(written(node, net));
        if (!initialp) return false;
        AstConst* const valuep = m_outside[net] ? nullptr : computed(node, net);
        bool same = true;
        for (const auto& range : node.writeRanges) {
            if (find(range.first) != net) continue;
            range.second.foreach([&](uint64_t lo, uint64_t hi) {
                const int width = static_cast<int>(hi - lo);
                const bool known = valuep && valuep->width() == width;
                for (int bit = 0; bit < width; ++bit) {
                    const int at = static_cast<int>(lo) + bit;
                    if (initialp->num().bitIsXZ(at)) continue;
                    if (!known || valuep->num().bitIsXZ(bit)
                        || valuep->num().bitIs1(bit) != initialp->num().bitIs1(at)) {
                        same = false;
                    }
                }
            });
        }
        if (valuep) valuep->deleteTree();
        initialp->deleteTree();
        return same;
    }
    //! Report the logic between registers or inputs and a clock or an asynchronous control if a
    //! signal of it may start with another value than the logic gives. The change to that is an
    //! event in simulation, while hardware only has the second value.
    void auditStartup(int from, const std::string& what) {
        std::vector<int> todo{from};
        std::set<int> seen{from};
        while (!todo.empty()) {
            const int at = todo.back();
            todo.pop_back();
            for (const int index : m_drivers[at]) {
                const Node& node = m_nodes[index];
                if (!isLogic(node)) continue;
                for (const int read : node.reads) {
                    if (!m_startups.count(read) && seen.insert(read).second) todo.push_back(read);
                }
                if (node.blockp->kind == Kind::PIN) continue;
                if (startsSettled(index, at)) continue;
                report(node, what + " " + name(from)
                                 + " may have an event at startup, as the initial value of "
                                 + sourceName(written(node, at))
                                 + " may differ from the one that drives it");
                return;
            }
        }
        m_startups.insert(seen.begin(), seen.end());
    }
    //! Report the registers of a clock that nothing changes after startup
    void auditFixedClock(int clock) {
        std::vector<int> todo{clock};
        std::set<int> seen{clock};
        while (!todo.empty()) {
            const int at = todo.back();
            todo.pop_back();
            if (m_outside[at]) return;
            for (const int index : m_drivers[at]) {
                const Node& node = m_nodes[index];
                const bool clocked = node.blockp->kind == Kind::REGISTER;
                for (const int source : clocked ? node.clocks : node.reads) {
                    if (seen.insert(source).second) todo.push_back(source);
                }
            }
        }
        for (const Node& node : m_nodes) {
            if (!std::count(node.clocks.begin(), node.clocks.end(), clock)) continue;
            report(node, "Clock " + name(clock) + " never changes after startup");
        }
    }
    //! Report the asynchronous controls of a register that may have extra pulses
    void auditControls(const Node& node) {
        if (node.blockp->kind != Kind::ASYNC) return;
        bool pulses = false;
        for (const int read : node.reads) {
            if (!arrival(read).pulses) continue;
            pulses = true;
            report(node, "Asynchronous control " + name(read)
                             + " is the output of logic, which may pulse"
                               " between delta cycles");
        }
        if (pulses || !joined(node).pulses) return;
        std::string names;
        for (const int read : node.reads) names += (names.empty() ? "" : ", ") + name(read);
        report(node, "Asynchronous controls " + names
                         + " may change in different delta cycles, which may give a pulse");
    }

    //! Report the logic of a derived clock that may give it extra edges
    void auditClockLogic(int clock) {
        std::vector<int> todo{clock};
        std::set<int> seen{clock};
        while (!todo.empty()) {
            const int at = todo.back();
            todo.pop_back();
            std::set<const AstNode*> driverps;
            for (const int index : m_drivers[at]) driverps.insert(m_nodes[index].blockp->nodep);
            const bool several = driverps.size() > 1;
            for (const int index : m_drivers[at]) {
                const Node& node = m_nodes[index];
                if (node.blockp->kind == Kind::REGISTER) continue;
                if (node.blockp->kind == Kind::ASYNC && node.blockp->readBits <= 1) continue;
                std::set<int> sources;
                for (const int read : node.reads) {
                    if (!isConstant(read)) sources.insert(read);
                }
                if (several || sources.size() > 1
                    || (node.blockp->kind != Kind::PIN && node.blockp->readBits > 1)) {
                    report(node, "Clock " + name(clock)
                                     + " is the output of logic, which may give it extra edges"
                                       " between delta cycles");
                    return;
                }
                for (const int source : sources) {
                    if (seen.insert(source).second) todo.push_back(source);
                }
            }
        }
    }
    void auditDerivedClock(int clock) {
        auditClockLogic(clock);
        // All that may change other than one delta after this clock
        std::vector<bool> marked(m_parent.size(), false);
        std::vector<int> todo;
        const auto mark = [&](int net) {
            if (marked[net]) return;
            marked[net] = true;
            todo.push_back(net);
        };
        mark(clock);
        for (std::size_t i = 0; i < m_parent.size(); ++i) {
            if (m_outside[i]) mark(i);
        }
        for (const Node& node : m_nodes) {
            if (node.blockp->kind != Kind::REGISTER) continue;
            if (node.clocks.size() == 1 && node.clocks[0] == clock) continue;
            for (const int write : node.writes) mark(write);
        }
        spread(marked, todo);
        for (const Node& node : m_nodes) {
            if (!std::count(node.clocks.begin(), node.clocks.end(), clock)) continue;
            const auto it = std::find_if(node.reads.begin(), node.reads.end(),
                                         [&](int read) { return marked[read]; });
            if (it == node.reads.end()) continue;
            report(node, "Register on derived clock " + name(clock) + " samples " + name(*it)
                             + ", which is not driven from that clock alone; delta cycles decide"
                               " whether it gets the old or the new value");
        }
    }
    void audit() {
        auditLoops();
        // What follows is by net, without bits, so a net is one with those of its inout ports
        for (const auto& pair : m_inouts) m_parent[find(pair.first)] = find(pair.second);
        const std::size_t nets = m_parent.size();
        m_drivers.resize(nets);
        m_readers.resize(nets);
        m_arrivals.resize(nets);
        m_state.assign(nets, 0);
        std::set<int> clocks;
        for (std::size_t i = 0; i < m_nodes.size(); ++i) {
            Node& node = m_nodes[i];
            for (std::vector<int>* const listp : {&node.clocks, &node.reads, &node.writes}) {
                for (int& net : *listp) net = find(net);
                std::sort(listp->begin(), listp->end());
                listp->erase(std::unique(listp->begin(), listp->end()), listp->end());
            }
            if (node.blockp->kind == Kind::PIN && node.reads == node.writes) continue;
            for (const int net : node.writes) m_drivers[net].push_back(i);
            for (const int net : node.reads) m_readers[net].push_back(i);
            clocks.insert(node.clocks.begin(), node.clocks.end());
        }
        for (std::size_t i = 0; i < nets; ++i) {
            if (find(i) != static_cast<int>(i) && m_outside[i]) m_outside[find(i)] = true;
        }
        // The level of a clock as data
        std::vector<bool> marked(nets, false);
        std::vector<int> todo;
        for (const int clock : clocks) {
            if (isConstant(clock) || !isPrimary(clock)) continue;
            marked[clock] = true;
            todo.push_back(clock);
        }
        spread(marked, todo);
        for (const Node& node : m_nodes) {
            if (node.blockp->kind != Kind::REGISTER) continue;
            for (const int read : node.reads) {
                if (!marked[read]) continue;
                report(node, "Register samples " + name(read)
                                 + ", which is or depends on the level of a clock");
                break;
            }
        }
        for (const Node& node : m_nodes) auditControls(node);
        std::set<int> controls;
        for (const Node& node : m_nodes) {
            if (node.blockp->kind != Kind::ASYNC) continue;
            for (const int read : node.reads) {
                if (controls.insert(read).second) auditStartup(read, "Asynchronous control");
            }
        }
        for (const int clock : clocks) {
            auditFixedClock(clock);
            auditStartup(clock, "Clock");
            if (!isPrimary(clock)) auditDerivedClock(clock);
        }
        flushReports();
    }
    //! Report logic without a clock that feeds itself, first by net, then by bit. A loop of bits
    //! is also one of their nets, so only the nets and nodes on each of those are looked at again.
    void auditLoops() {
        std::vector<int> all(m_nodes.size());
        std::iota(all.begin(), all.end(), 0);
        std::map<uint32_t, std::vector<int>> cycles;  // Nodes on each loop
        const std::map<int, uint32_t> nets = loops(all, nullptr, &cycles);
        std::set<int> firsts;  // A net of each loop
        for (const auto& cycle : cycles) {
            const std::function<bool(int)> wanted = [&](int net) {
                const auto it = nets.find(net);
                return it != nets.end() && it->second == cycle.first;
            };
            std::set<uint32_t> reported;
            for (const auto& entry : loops(cycle.second, &wanted, nullptr)) {
                if (reported.insert(entry.second).second) firsts.insert(entry.first);
            }
        }
        for (const int net : firsts) {
            m_varps[net]->v3warn(VHDLAUDIT, "Signal " << sourceName(m_varps[net])
                                                      << " depends on itself without a clock"
                                                         " between; put a register in the loop");
        }
    }
    //! Add how the bits of nets depend on each other by a node, false if that is not known. Adds
    //! the vertices of logic to `logicps`.
    bool addFlow(V3Graph& graph, const Node& node,
                 const std::function<V3GraphVertex*(int, uint64_t)>& bitVertex,
                 std::vector<const V3GraphVertex*>& logicps) {
        const Block& block = *node.blockp;
        if (!isLogic(node)) return false;
        std::unordered_map<const AstVar*, int> nets;
        for (std::size_t i = 0; i < block.readps.size(); ++i) {
            nets.emplace(block.readps[i], find(node.readRanges[i].first));
        }
        for (std::size_t i = 0; i < block.writeps.size(); ++i) {
            nets.emplace(block.writeps[i], find(node.writeRanges[i].first));
        }
        BitFlow flow{graph, [&](AstVar* varp, uint64_t bit) -> V3GraphVertex* {
                         const auto it = nets.find(varp);
                         return it == nets.end() ? nullptr : bitVertex(it->second, bit);
                     }};
        if (AstPin* const pinp = VN_CAST(block.nodep, Pin)) {
            AstNodeExpr* const exprp = VN_AS(pinp->exprp(), NodeExpr);
            AstVarRef* const refp = VN_CAST(exprp->baseFromp(true), VarRef);
            const uint64_t width = std::max(pinp->modVarp()->width(), 1);
            const bool out = !block.writeps.empty();
            const int port = (out ? node.readRanges : node.writeRanges).back().first;
            const auto portBit = [&](uint64_t bit) { return bitVertex(find(port), bit); };
            if (!exprp->dtypep() || static_cast<uint64_t>(exprp->width()) != width) return false;
            if (!out) {
                flow.addActual(exprp, portBit, width);
                return true;
            }
            int lsb = 0;
            int bits = 0;
            if (!refp || !selectedBits(refp, lsb, bits) || static_cast<uint64_t>(bits) != width) {
                return false;
            }
            const int net = nets.at(refp->varp());
            for (uint64_t bit = 0; bit < width; ++bit) {
                V3GraphVertex* const fromp = portBit(bit);
                V3GraphVertex* const top = bitVertex(net, lsb + bit);
                if (fromp && top) new V3GraphEdge{&graph, fromp, top, 1};
            }
            return true;
        }
        const bool followed = flow.addBlock(block.nodep);
        const auto& vertexps = flow.vertexps();
        logicps.insert(logicps.end(), vertexps.begin(), vertexps.end());
        return followed;
    }
    //! The nets that these nodes connect in a loop -> a number for that loop, which starts at 1.
    //! Follows the bits of the `wantedp` nets, or all nets as a whole if that is null. Also gives
    //! the nodes of each loop.
    std::map<int, uint32_t> loops(const std::vector<int>& nodes,
                                  const std::function<bool(int)>* wantedp,
                                  std::map<uint32_t, std::vector<int>>* cyclesp) {
        V3Graph graph;
        std::map<std::pair<int, uint64_t>, V3GraphVertex*> vertexps;
        const auto bitVertex = [&](int net, uint64_t bit) -> V3GraphVertex* {
            if (wantedp && !(*wantedp)(net)) return nullptr;
            V3GraphVertex*& vtxp = vertexps[std::make_pair(net, bit)];
            if (!vtxp) vtxp = new V3GraphVertex{&graph};
            return vtxp;
        };
        const auto each = [&](const std::vector<std::pair<int, VIntervalSet<uint64_t>>>& ranges,
                              const std::function<void(V3GraphVertex*)>& f) {
            for (const auto& range : ranges) {
                const int net = find(range.first);
                if (!wantedp) {
                    f(bitVertex(net, 0));
                } else if ((*wantedp)(net)) {
                    range.second.foreach([&](uint64_t lo, uint64_t hi) {
                        for (uint64_t bit = lo; bit < hi; ++bit) f(bitVertex(net, bit));
                    });
                }
            }
        };
        std::vector<const V3GraphVertex*> logicps;
        std::vector<std::pair<int, const V3GraphVertex*>> nodeVtxps;
        for (const int index : nodes) {
            const Node& node = m_nodes[index];
            if (node.blockp->kind == Kind::REGISTER) continue;
            if (wantedp && addFlow(graph, node, bitVertex, logicps)) continue;
            V3GraphVertex* const nodeVtxp = new V3GraphVertex{&graph};
            nodeVtxps.emplace_back(index, nodeVtxp);
            if (node.blockp->kind != Kind::PIN) logicps.push_back(nodeVtxp);
            each(node.readRanges,
                 [&](V3GraphVertex* vtxp) { new V3GraphEdge{&graph, vtxp, nodeVtxp, 1}; });
            each(node.writeRanges,
                 [&](V3GraphVertex* vtxp) { new V3GraphEdge{&graph, nodeVtxp, vtxp, 1}; });
        }
        graph.stronglyConnected(&V3GraphEdge::followAlwaysTrue);
        // Ports and actuals alone are one signal, which an inout port connects in both directions
        std::set<uint32_t> colors;
        for (const V3GraphVertex* const vtxp : logicps) colors.insert(vtxp->color());
        colors.erase(0);  // No loop
        std::map<int, uint32_t> result;
        for (const auto& entry : vertexps) {
            const uint32_t color = entry.second->color();
            if (colors.count(color)) result[entry.first.first] = color;
        }
        for (const auto& entry : nodeVtxps) {
            const uint32_t color = entry.second->color();
            if (cyclesp && colors.count(color)) (*cyclesp)[color].push_back(entry.first);
        }
        return result;
    }

    //! Report each of the given processes that a clock depends on. They are logic by what they
    //! drive, but stay event-driven, so the clock comes after the registers in front have changed.
    void findLate() {
        struct Wanted final {
            VIntervalSet<uint64_t> bits;  // Bits still to be looked at
            const AstVar* clockp = nullptr;  // The clock that depends on them
        };
        std::map<int, Wanted> todo;  // By net
        const auto want = [&](int net, const VIntervalSet<uint64_t>& bits, const AstVar* clockp) {
            Wanted& wanted = todo[find(net)];
            wanted.bits.add(bits);
            if (!wanted.clockp) wanted.clockp = clockp;
        };
        std::vector<std::vector<std::pair<int, const VIntervalSet<uint64_t>*>>> drivers(
            m_parent.size());
        for (std::size_t i = 0; i < m_nodes.size(); ++i) {
            const Node& node = m_nodes[i];
            const Block& block = *node.blockp;
            for (std::size_t clock = 0; clock < block.clockps.size(); ++clock) {
                want(node.clocks[clock], block.clockRanges[clock], block.clockps[clock]);
            }
            if (!isLogic(node)) continue;
            for (const auto& range : node.writeRanges) {
                drivers[find(range.first)].emplace_back(i, &range.second);
            }
        }
        std::vector<VIntervalSet<uint64_t>> seen(m_parent.size());
        std::vector<bool> done(m_nodes.size(), false);
        while (!todo.empty()) {
            const int net = todo.begin()->first;
            const Wanted wanted = std::move(todo.begin()->second);
            todo.erase(todo.begin());
            const VIntervalSet<uint64_t> bits = wanted.bits.minus(seen[net]);
            if (bits.empty()) continue;
            seen[net].add(bits);
            for (const auto& driver : drivers[net]) {
                if (done[driver.first] || bits.minus(*driver.second) == bits) continue;
                done[driver.first] = true;
                const Node& node = m_nodes[driver.first];
                if (m_latepsp->count(node.blockp->nodep)) {
                    node.blockp->nodep->v3warn(
                        COMBDLY, "Clock " << wanted.clockp->prettyNameQ()
                                          << " passes a process that is no plain logic, so it may"
                                             " arrive after the data of the registers that it"
                                             " clocks");
                }
                for (const auto& range : node.readRanges) {
                    want(range.first, range.second, wanted.clockp);
                }
            }
        }
    }

    //! The modules of this frontend that nothing audited instantiates: each top, and what a module
    //! or a bind of another language instantiates. With `report`, tell once for each of the latter
    //! that nothing follows the signals there.
    std::vector<AstNodeModule*> outermost(const std::vector<AstNodeModule*>& topps,
                                          bool report) const {
        const auto isOurs = [&](const AstNodeModule* modp) {
            const auto it = m_moduleps.find(modp->name());
            return it != m_moduleps.end() && it->second == modp;
        };
        std::vector<AstNodeModule*> resultps;
        std::unordered_set<const AstNodeModule*> outerps;  // Those in resultps
        std::unordered_set<const AstNodeModule*> reportedps;  // Where the audit stops
        const auto add = [&](AstNodeModule* modp) {
            if (isOurs(modp) && outerps.insert(modp).second) resultps.push_back(modp);
        };
        for (AstNodeModule* const topp : topps) add(topp);
        for (const Design::Instance& instance : m_design.instances) {
            if (!isOurs(instance.modp) || (isOurs(instance.parentp) && !instance.bound)) continue;
            add(instance.modp);
            if (!report || !reportedps.insert(instance.parentp).second) continue;
            instance.cellp->v3warn(
                VHDLUNCHECKED,
                "The audit does not follow signals through Verilog: each instance of "
                "VHDL in module "
                    << instance.parentp->prettyNameQ() << " is audited on its own");
        }
        return resultps;
    }

public:
    // CONSTRUCTORS
    //! Audits the modules of this frontend in the design below `designTopps`, which may be of
    //! another language. With `latepsp`, only report those that a clock depends on.
    TimingAudit(const Design& design, const std::vector<AstNodeModule*>& designTopps,
                const std::unordered_set<const AstNode*>* latepsp = nullptr)
        : m_design{design}
        , m_latepsp{latepsp} {
        for (AstNodeModule* const modp : design.moduleps) m_moduleps[modp->name()] = modp;
        const std::vector<AstNodeModule*> topps = outermost(designTopps, !latepsp);
        // A place where a comment disables the messages is no reason to leave out others
        const FileLine options{FileLine::builtInFilename()};
        if (!latepsp
            && (topps.empty()
                || (options.warnIsOff(V3ErrorCode::VHDLAUDIT)
                    && options.warnIsOff(V3ErrorCode::VHDLUNCHECKED)
                    && options.warnIsOff(V3ErrorCode::VHDLCLOCK)))) {
            return;
        }
        for (AstNodeModule* const topp : topps) m_cellps[topp].push_back(nullptr);
        std::vector<AstNodeModule*> pending = topps;
        while (!pending.empty()) {
            AstNodeModule* const modp = pending.back();
            pending.pop_back();
            if (m_modules.count(modp)) continue;
            collect(modp);
            for (const Port& port : m_modules[modp].instances) pending.push_back(port.modp);
        }
        for (AstNodeModule* const topp : topps) {
            const int top = m_instances;
            for (AstNode* nodep = topp->stmtsp(); nodep; nodep = nodep->nextp()) {
                AstVar* const varp = VN_CAST(nodep, Var);
                if (varp && varp->isNonOutput()) m_outside[net(top, topp, varp)] = true;
            }
            addInstance(topp, "", 0);
        }
        if (latepsp) {
            findLate();
            return;
        }
        for (AstVar* const varp : m_drivenps) auditDrivers(varp, m_drives[varp]);
        for (AstNode* modp = v3Global.rootp()->modulesp(); modp; modp = modp->nextp()) {
            for (AstNode* nodep = VN_AS(modp, NodeModule)->stmtsp(); nodep;
                 nodep = nodep->nextp()) {
                AstVar* const varp = VN_CAST(nodep, Var);
                const auto it = m_packageDrives.find(varp);
                if (it != m_packageDrives.end()) auditDrivers(varp, it->second);
            }
        }
        m_origins.clear();
        audit();
    }
    ~TimingAudit() {
        for (const auto& entry : m_settledps) {
            if (entry.second) entry.second->deleteTree();
        }
    }
    VL_UNCOPYABLE(TimingAudit);
};

//! The tops of the design, and what a Verilog module instantiates, which is not linked yet
std::vector<AstNodeModule*> outerModules(AstNetlist* rootp, const Design& design,
                                         const std::vector<AstNodeModule*>& topps) {
    std::set<std::string> names;
    for (const AstNodeModule* const modp : topps) names.insert(modp->name());
    rootp->foreach([&](const AstCell* cellp) {
        for (const AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            if (!pinp->modVarp()) names.insert(cellp->modName());
        }
    });
    for (const Design::Instance& instance : design.instances) {
        // One that sets generics is of a stand-in until V3Param
        const AstPin* const pinp = instance.cellp->pinsp();
        if (instance.modp && pinp && !pinp->modVarp()) names.insert(instance.modp->name());
    }
    std::vector<AstNodeModule*> resultps;
    for (AstNodeModule* const modp : rootp->modulespList()) {
        if (names.count(modp->name())) resultps.push_back(modp);
    }
    return resultps;
}

//######################################################################
// Let combinational logic print only what is new
//
// How often logic is evaluated depends on the schedule, so a message appears when its statement
// is reached and was not in the evaluation before, or when its text is another one. An object of
// the process keeps what its messages had to say in these two evaluations, see VlVhdlMessages.
//
//     messages.start();
//     ...
//     arg = ...;
//     if (messages.isNew(3, arg)) $display("...", arg);
//
// The copies of a statement, as in an unrolled loop, have the same number. The writes of the
// object are not for the scheduler, as those of V3Coverage, or the logic would depend on
// itself. The statements that end the simulation run only when they are new too, as a
// second $finish ends the program.
//
// With --vhdl-all-messages another method of the object, which is always true, decides. So later
// passes treat the process in the same way.

using Inputs = std::set<AstVar*, AstVarLess>;

//! What a process reads and does not compute itself
Inputs inputsOf(AstAlways* alwaysp) {
    std::unordered_set<const AstVar*> ownps;
    alwaysp->stmtsp()->foreachAndNext([&](const AstVarRef* refp) {
        if (refp->access().isWriteOrRW()) ownps.insert(refp->varp());
    });
    Inputs resultps;
    alwaysp->stmtsp()->foreachAndNext([&](const AstVarRef* refp) {
        if (!refp->varp()->isParam() && !ownps.count(refp->varp())) resultps.insert(refp->varp());
    });
    return resultps;
}

//! Each change of an input is an evaluation. `process` is the number of this process.
void guardMessages(AstAlways* alwaysp, const Inputs& inputps, int process) {
    FileLine* const flp = quietFileline(alwaysp->fileline());
    AstCDType* const objectDtp = new AstCDType{flp, "VlVhdlMessages"};
    v3Global.rootp()->typeTablep()->addTypesp(objectDtp);
    v3Global.setUsesVhdlMessages();
    const auto newVar = [&](const std::string& suffix, AstNodeDType* dtp) {
        AstVar* const varp = new AstVar{flp, VVarType::MODULETEMP,
                                        "__Vmessages" + cvtToStr(process) + suffix, dtp};
        varp->trace(false);
        alwaysp->addHereThisAsNext(varp);
        return varp;
    };
    AstVar* const objectp = newVar("", objectDtp);
    objectp->setIgnoreSchedWrite();
    int args = 0;  // Number of computed arguments, for the names of their variables
    std::vector<AstNodeStmt*> messageps;
    alwaysp->foreach([&](AstNodeStmt* nodep) {
        if (BodyVisitor::isMessage(nodep)) messageps.push_back(nodep);
    });
    std::map<std::string, std::size_t> numbers;  // Of the statements in the source
    for (AstNodeStmt* const messagep : messageps) {
        AstDisplay* const displayp = VN_CAST(messagep, Display);
        AstSFormatF* const fmtp = displayp ? displayp->fmtp() : nullptr;
        const std::string key = messagep->fileline()->ascii() + ' ' + messagep->typeName() + ' '
                                + (fmtp ? fmtp->text() : "");
        const std::size_t number = numbers.emplace(key, numbers.size()).first->second;
        AstCExpr* const condp = new AstCExpr{flp, "", 1};
        condp->add(new AstVarRef{flp, objectp, VAccess::READWRITE});
        condp->add((displayp && v3Global.opt.vhdlAllMessages() ? ".isAny(" : ".isNew(")
                   + cvtToStr(number));
        AstIf* const ifp = new AstIf{flp, condp};
        messagep->replaceWith(ifp);
        ifp->addThensp(messagep);
        for (AstNodeExpr *argp = fmtp ? fmtp->exprsp() : nullptr, *nextp; argp; argp = nextp) {
            nextp = VN_AS(argp->nextp(), NodeExpr);
            // Another one is computed again for the few that are printed. A variable for each
            // would give each message a block of statements, and V3Reorder is quadratic in those.
            if (!argp->isPure() || isLargeToCopy(argp)) {
                AstVar* const varp = newVar("_" + cvtToStr(args++), argp->dtypep());
                AstNodeExpr* const readp = new AstVarRef{flp, varp, VAccess::READ};
                argp->replaceWith(readp);
                ifp->addHereThisAsNext(
                    new AstAssign{flp, new AstVarRef{flp, varp, VAccess::WRITE}, argp});
                argp = readp;
            }
            condp->add(", ");
            condp->add(argp->cloneTree(false));
        }
        condp->add(")");
    }
    // V3Split may put the messages into a process of their own. The start reads everything that
    // the process does, so that they are still evaluated with the rest. This matters for a message
    // that does not depend on a signal, but on the time.
    AstCStmt* const startp = new AstCStmt{flp};
    for (AstVar* const varp : inputps) {
        startp->add("(void)(");
        startp->add(new AstVarRef{flp, varp, VAccess::READ});
        startp->add(");\n");
    }
    startp->add(new AstVarRef{flp, objectp, VAccess::READWRITE});
    startp->add(".start();");
    alwaysp->stmtsp()->addHereThisAsNext(startp);
}

//######################################################################
// Find and convert the combinational processes of the whole design

class CombProcesses final {
    // TYPES
    //! A statement of a module, or a port association, which connects like an assignment
    struct Block final {
        AstNode* nodep;  // The statement or pin
        std::unique_ptr<BodyVisitor> bodyp;  // Set while the process is a candidate
        bool comb = false;  // Combinational as emitted
        std::vector<AstVar*> readps;  // Variables it reads
        std::vector<AstVar*> writeps;  // Variables it writes
        explicit Block(AstNode* nodep_)
            : nodep{nodep_} {}
        bool isComb() const { return comb || bodyp; }
    };

    // STATE
    Design& m_design;  // What the lowering found
    std::vector<Block> m_blocks;  // Statements of the design
    std::vector<Block> m_foreign;  // What Verilog may connect by logic
    std::unordered_map<AstVar*, std::vector<DrivenBits>> m_writes;  // By the index of a block
    VarBits m_sharedps;  // Bits of each variable that several blocks write
    std::size_t m_converted = 0;  // Statistic
    std::size_t m_reporting = 0;  // Statistic
    int m_nexts = 0;  // Number of variables added
    //! Inputs that a process with messages had before splitMessages()
    std::unordered_map<const AstAlways*, Inputs> m_inputps;

    // METHODS
    void addRef(AstVarRef* refp, bool read, bool write) {
        AstVar* const varp = refp->varp();
        if (read) m_blocks.back().readps.push_back(varp);
        if (!write) return;
        m_blocks.back().writeps.push_back(varp);
        bool exact = false;
        std::vector<DrivenBits>& writes = m_writes[varp];
        refBits(refp, exact).foreach([&](uint64_t lo, uint64_t hi) {
            writes.push_back({lo, hi, m_blocks.size() - 1});
        });
    }
    void addPin(AstPin* pinp) {
        AstVar* const portp = pinp->modVarp();
        if (!portp || !pinp->exprp()) return;
        const bool in = portp->isNonOutput();
        const bool out = portp->isWritable();
        m_blocks.emplace_back(pinp);
        Block& block = m_blocks.back();
        block.comb = !(in && out);  // Any statement may drive either side of an inout
        if (in) {
            block.writeps.push_back(portp);
            const uint64_t width = std::max(portp->width(), 1);
            m_writes[portp].push_back({0, width, m_blocks.size() - 1});
        }
        if (out) block.readps.push_back(portp);
        pinp->exprp()->foreach([&](AstVarRef* refp) { addRef(refp, in, out); });
    }
    void addStmt(AstNode* nodep) {
        m_blocks.emplace_back(nodep);
        AstAlways* const alwaysp = VN_CAST(nodep, Always);
        std::unique_ptr<BodyVisitor> bodyp;
        const auto it = m_design.processes.find(nodep);
        const bool concurrent = alwaysp && toProcess(alwaysp);
        if (concurrent
            || (alwaysp && it != m_design.processes.end()
                && it->second.kind == Design::ProcessInfo::LOGIC)) {
            clearLines(alwaysp);
            bodyp.reset(new BodyVisitor{alwaysp->stmtsp()});
            bodyp->removeDead(alwaysp->stmtsp());
        }
        std::unordered_set<const AstVarRef*> holdps;  // What a hold reads, which is no input
        nodep->foreach([&](AstAssignDly* assignp) {
            if (!isHold(assignp)) return;
            const AstVar* const varp = VN_AS(assignp->rhsp()->baseFromp(true), VarRef)->varp();
            assignp->rhsp()->foreach([&](const AstVarRef* refp) { holdps.insert(refp); });
        });
        const auto addRefs = [&](AstVarRef* refp) {
            addRef(refp, refp->access().isReadOrRW() && !holdps.count(refp),
                   refp->access().isWriteOrRW());
        };
        if (!alwaysp) {
            nodep->foreach(addRefs);
            return;
        }
        // Without its sensitivity list, which does not matter for logic and may have more
        alwaysp->stmtsp()->foreachAndNext(addRefs);
        Block& block = m_blocks.back();
        block.comb = alwaysp->keyword() == VAlwaysKwd::CONT_ASSIGN;
        if (!bodyp) return;
        // A shared variable has no events
        if (bodyp->isLogic(alwaysp->stmtsp()) && alwaysp->forall([&](const AstVarRef* refp) {
                return !m_design.sharedVariables.count(refp->varp());
            })) {
            block.bodyp = std::move(bodyp);
        }
    }
    //! Let a concurrent statement with messages, in a function that it calls, assign as a process
    //! does, so that the same rules apply. True if it does. makeComb() undoes this.
    static bool toProcess(AstAlways* alwaysp) {
        if (alwaysp->keyword() != VAlwaysKwd::CONT_ASSIGN) return false;
        if (hasMessage(alwaysp)) {
            replaceAssigns(alwaysp, [](FileLine* flp, AstNodeExpr* lhsp, AstNodeExpr* rhsp) {
                return new AstAssignDly{flp, lhsp, rhsp};
            });
        }
        return alwaysp->exists([](const AstAssignDly*) { return true; });
    }
    //! Replace the assignments of signals
    template <typename T_New>
    static void replaceAssigns(AstAlways* alwaysp, T_New newAssign) {
        std::vector<AstNodeAssign*> assignps;
        alwaysp->foreach([&](AstNodeAssign* assignp) {
            if (!VN_IS(assignp, Assign)) assignps.push_back(assignp);
        });
        for (AstNodeAssign* const assignp : assignps) {
            assignp->replaceWith(newAssign(assignp->fileline(), assignp->lhsp()->unlinkFrBack(),
                                           assignp->rhsp()->unlinkFrBack()));
            assignp->deleteTree();
        }
    }
    //! A variable of type line that is empty at the end of every run need not be kept for the
    //! next one: let the process start with an empty one.
    void clearLines(AstAlways* alwaysp) const {
        KnownValues lines;
        alwaysp->stmtsp()->foreachAndNext([&](const AstSFormat* formatp) {
            const AstVarRef* const refp = VN_CAST(formatp->lhsp(), VarRef);
            if (refp && !m_design.sharedVariables.count(refp->varp())) {
                lines.emplace(refp->varp(), false);
            }
        });
        if (lines.empty()) return;
        const BodyVisitor body{alwaysp->stmtsp(), false, lines};
        const auto& variableps = body.variableps();
        for (AstVar* const varp :
             std::set<AstVar*, AstVarLess>{variableps.begin(), variableps.end()}) {
            if (!body.early().count(varp) || !lines.count(varp) || !body.leavesEmpty(varp))
                continue;
            FileLine* const flp = alwaysp->fileline();
            alwaysp->stmtsp()->addHereThisAsNext(
                new AstSFormat{flp, new AstSFormatF{flp, "", false, nullptr},
                               new AstVarRef{flp, varp, VAccess::WRITE}});
        }
    }
    void collect(AstNetlist* rootp) {
        for (AstNodeModule* const modp : rootp->modulespList()) {
            for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
                if (AstCell* const cellp = VN_CAST(nodep, Cell)) {
                    for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
                        addPin(pinp);
                    }
                } else if (!VN_IS(nodep, Var) && !VN_IS(nodep, InitialStatic)) {
                    addStmt(nodep);
                }
            }
        }
    }
    //! Any input of a module instance of Verilog may reach any output of it, and any output of the
    //! VHDL that Verilog instantiates any input of that
    void collectForeign(AstNetlist* rootp) {
        const auto add = [&](const AstNodeModule* modp, bool outside, Block& block) {
            for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
                AstVar* const varp = VN_CAST(nodep, Var);
                if (!varp || !varp->isIO()) continue;
                if (varp->isWritable()) (outside ? block.readps : block.writeps).push_back(varp);
                if (varp->isNonOutput()) (outside ? block.writeps : block.readps).push_back(varp);
            }
        };
        const auto addBlock = [&]() -> Block& {
            m_foreign.emplace_back(nullptr);
            m_foreign.back().comb = true;
            return m_foreign.back();
        };
        for (const auto& entry : m_design.foreigns) add(entry.second.standInp, false, addBlock());
        Block& outside = addBlock();
        for (const AstNodeModule* const modp : outerModules(rootp, m_design, {}))
            add(modp, true, outside);
    }
    //! The variables that depend on themselves through the combinational blocks, and with
    //! 'foreign' maybe through Verilog
    std::unordered_set<const AstVar*> findLoops(bool foreign) const {
        V3Graph graph;
        std::unordered_map<const AstVar*, V3GraphVertex*> vertexps;
        const auto vertexp = [&](const AstVar* varp) {
            V3GraphVertex*& vtxp = vertexps[varp];
            if (!vtxp) vtxp = new V3GraphVertex{&graph};
            return vtxp;
        };
        const auto addBlock = [&](const Block& block) {
            if (!block.isComb()) return;
            V3GraphVertex* const blockVtxp = new V3GraphVertex{&graph};
            for (const AstVar* const varp : block.readps) {
                new V3GraphEdge{&graph, vertexp(varp), blockVtxp, 1};
            }
            for (const AstVar* const varp : block.writeps) {
                new V3GraphEdge{&graph, blockVtxp, vertexp(varp), 1};
            }
        };
        for (const Block& block : m_blocks) addBlock(block);
        if (foreign) {
            for (const Block& block : m_foreign) addBlock(block);
        }
        graph.stronglyConnected(&V3GraphEdge::followAlwaysTrue);
        std::unordered_set<const AstVar*> resultps;
        for (const auto& entry : vertexps) {
            if (entry.second->color()) resultps.insert(entry.first);
        }
        return resultps;
    }
    static bool hasMessage(const AstNode* nodep) {
        return nodep->exists([](const AstNode* subp) { return BodyVisitor::isMessage(subp); });
    }
    //! Whether the process is in a loop and has messages
    static bool reportsLoop(const Block& block, const std::unordered_set<const AstVar*>& loopps) {
        if (!block.bodyp || !block.isComb()) return false;
        const auto& variableps = block.bodyp->variableps();
        const auto inLoop
            = [&](AstVar* varp) { return loopps.count(varp) != 0 && !variableps.count(varp); };
        return std::any_of(block.readps.begin(), block.readps.end(), inLoop)
               && std::any_of(block.writeps.begin(), block.writeps.end(), inLoop)
               && hasMessage(block.nodep);
    }
    //! Whether every run that gets to these statements ends the simulation
    static bool alwaysEnds(const AstNode* stmtsp) {
        for (; stmtsp; stmtsp = stmtsp->nextp()) {
            if (BodyVisitor::endsRun(stmtsp)) return true;
            const std::vector<AstNode*> branchps = BodyVisitor::branchesOf(stmtsp);
            if (!branchps.empty() && std::all_of(branchps.begin(), branchps.end(), alwaysEnds)) {
                return true;
            }
            if (stmtsp->exists([](const AstJumpGo*) { return true; })) return false;
        }
        return false;
    }
    //! Values do not matter once the simulation has ended, so leave out the branches that end it.
    //! If a loop may follow, they set a flag, which each loop tests first, as it may never end
    //! with what the source excludes that way. V3Split leaves a process with a jump as it is, so
    //! this is none.
    void dropEnds(AstAlways* alwaysp) {
        FileLine* const flp = quietFileline(alwaysp->fileline());
        AstVar* const endedp = new AstVar{
            flp, VVarType::MODULETEMP, "__Vended" + cvtToStr(m_nexts++), alwaysp->findBitDType()};
        dropEnds(alwaysp->stmtsp(), endedp, false);
        const auto isEnded = [&](const AstVarRef* refp) { return refp->varp() == endedp; };
        if (!alwaysp->exists(isEnded)) {
            VL_DO_DANGLING(endedp->deleteTree(), endedp);
            return;
        }
        alwaysp->addHereThisAsNext(endedp);
        alwaysp->foreach([&](AstLoop* loopp) {
            loopp->stmtsp()->addHereThisAsNext(new AstLoopTest{
                flp, loopp, new AstLogNot{flp, new AstVarRef{flp, endedp, VAccess::READ}}});
        });
        alwaysp->stmtsp()->addHereThisAsNext(newEnded(endedp, false));
    }
    static AstNodeStmt* newEnded(AstVar* endedp, bool value) {
        FileLine* const flp = endedp->fileline();
        return new AstAssign{flp, new AstVarRef{flp, endedp, VAccess::WRITE},
                             new AstConst{flp, AstConst::BitTrue{}, value}};
    }
    static void dropEnds(AstNode* stmtsp, AstVar* endedp, bool loopFollows) {
        const AstNode* lastp = nullptr;  // The last statement with a loop
        for (const AstNode* nodep = stmtsp; nodep; nodep = nodep->nextp()) {
            if (nodep->exists([](const AstLoop*) { return true; })) lastp = nodep;
        }
        for (AstNode *nodep = stmtsp, *nextp; nodep; nodep = nextp) {
            nextp = nodep->nextp();
            const bool follows = loopFollows || lastp;
            if (nodep == lastp) lastp = nullptr;
            if (BodyVisitor::endsRun(nodep)) {
                if (nextp) nextp->unlinkFrBackWithNext()->deleteTree();  // A jump
                if (follows) nodep->addHereThisAsNext(newEnded(endedp, true));
                VL_DO_DANGLING(nodep->unlinkFrBack()->deleteTree(), nodep);
                return;
            }
            AstIf* const ifp = VN_CAST(nodep, If);
            const bool thens = ifp && alwaysEnds(ifp->thensp());
            const bool elses = ifp && !thens && alwaysEnds(ifp->elsesp());
            for (AstNode* const branchp : BodyVisitor::branchesOf(nodep)) {
                dropEnds(branchp, endedp, follows);
            }
            if (AstJumpBlock* const blockp = VN_CAST(nodep, JumpBlock)) {
                dropEnds(blockp->stmtsp(), endedp, follows);
            }
            if (AstLoop* const loopp = VN_CAST(nodep, Loop)) {
                dropEnds(loopp->stmtsp(), endedp, true);
            }
            if (!thens && !elses) continue;
            // The other branch runs in any case
            if (AstNode* const keptp = thens ? ifp->elsesp() : ifp->thensp()) {
                ifp->addNextHere(keptp->unlinkFrBackWithNext());
            }
            AstNode* const endsp = thens ? ifp->thensp() : ifp->elsesp();
            if (endsp) endsp->unlinkFrBackWithNext()->deleteTree();
            if (!follows) {
                VL_DO_DANGLING(ifp->unlinkFrBack()->deleteTree(), ifp);
            } else if (thens) {
                ifp->addThensp(newEnded(endedp, true));
            } else {
                ifp->addElsesp(newEnded(endedp, true));
            }
        }
    }
    //! Let what the values of a process leave open where the simulation has ended start as zero.
    //! It would look like a latch or a stored variable, which `before` did not have.
    static void assignAtEnds(AstAlways* valuesp, const BodyVisitor& before) {
        const BodyVisitor body{valuesp->stmtsp()};
        FileLine* const flp = valuesp->fileline();
        const auto& written = body.written();
        for (const auto& entry : std::map<AstVar*, VIntervalSet<uint64_t>, AstVarLess>{
                 written.begin(), written.end()}) {
            AstVar* const varp = entry.first;
            const bool signal = body.signalps().count(varp);
            if (signal ? body.assigns(varp) || !before.assigns(varp) : !body.early().count(varp)) {
                continue;
            }
            entry.second.foreach([&](uint64_t lo, uint64_t hi) {
                AstNodeExpr* const lhsp = bitsOf(flp, varp, VAccess::WRITE, lo, hi);
                AstNodeExpr* const rhsp = new AstConst{flp, AstConst::DTyped{}, lhsp->dtypep()};
                rhsp->dtypeFrom(lhsp);
                valuesp->stmtsp()->addHereThisAsNext(
                    signal ? static_cast<AstNodeStmt*>(new AstAssignDly{flp, lhsp, rhsp})
                           : new AstAssign{flp, lhsp, rhsp});
            });
        }
    }
    static AstNodeExpr* bitsOf(FileLine* flp, AstVar* varp, VAccess access, uint64_t lo,
                               uint64_t hi) {
        AstVarRef* const refp = new AstVarRef{flp, varp, access};
        const int width = static_cast<int>(hi - lo);
        // Also a string or a real number, which has no bits to select
        if (width == std::max(varp->width(), 1)) return refp;
        return new AstSel{flp, refp, new AstConst{flp, static_cast<uint32_t>(lo)}, width};
    }
    //! Move what computes the signals to a process of its own without messages. What is left has
    //! the messages, and computes the values that they need again.
    void splitMessages(AstAlways* alwaysp) {
        m_inputps.emplace(alwaysp, inputsOf(alwaysp));
        AstAlways* const valuesp = alwaysp->cloneTree(false);
        alwaysp->addHereThisAsNext(valuesp);
        dropEnds(valuesp);
        std::vector<AstNode*> dropps;
        valuesp->foreach([&](AstNode* nodep) {
            if (BodyVisitor::isMessage(nodep)) dropps.push_back(nodep);
        });
        for (AstNode* const nodep : dropps) nodep->unlinkFrBack();
        for (AstNode* const nodep : dropps) nodep->deleteTree();
        if (valuesp->stmtsp()) keepNeeded(valuesp, false);
        if (valuesp->stmtsp()) assignAtEnds(valuesp, BodyVisitor{alwaysp->stmtsp()});
        std::unordered_set<const AstVar*> signalps;
        std::vector<AstAssignDly*> assignps;
        alwaysp->foreach([&](AstAssignDly* assignp) {
            assignps.push_back(assignp);
            assignp->lhsp()->foreach([&](const AstVarRef* refp) {
                if (refp->access().isWriteOrRW()) signalps.insert(refp->varp());
            });
        });
        // Each has variables of its own, which may be partly unused now
        valuesp->foreach([&](const AstVarRef* refp) {
            AstVar* const varp = refp->varp();
            if (!refp->access().isWriteOrRW() || signalps.count(varp)) return;
            if (!varp->fileline()->warnIsOff(V3ErrorCode::UNUSEDSIGNAL)) {
                varp->fileline(new FileLine{varp->fileline()});
                varp->fileline()->modifyWarnOff(V3ErrorCode::UNUSEDSIGNAL, true);
            }
        });
        rename(valuesp, [&](const AstVarRef* refp) { return !signalps.count(refp->varp()); });
        for (AstAssignDly* const assignp : assignps) {
            // A function that is called for the value may have a message
            if (hasMessage(assignp)) {
                assignp->addHereThisAsNext(new AstAssign{assignp->fileline(),
                                                         assignp->lhsp()->cloneTree(false),
                                                         assignp->rhsp()->cloneTree(false)});
            }
            assignp->unlinkFrBack()->deleteTree();
        }
        rename(alwaysp, [&](const AstVarRef* refp) {
            return refp->access().isWriteOrRW() && signalps.count(refp->varp());
        });
        keepNeeded(alwaysp, true);
        const auto it = m_design.processes.find(alwaysp);
        if (!valuesp->stmtsp()) {  // Each value came with the end of the simulation
            VL_DO_DANGLING(valuesp->unlinkFrBack()->deleteTree(), valuesp);
        } else if (it != m_design.processes.end()) {
            m_design.processes.emplace(valuesp, it->second);
        }
    }
    //! Leave out what the values, or the messages, do not need
    static void keepNeeded(AstAlways* alwaysp, bool messages) {
        const BodyVisitor body{alwaysp->stmtsp()};
        BodyVisitor::prune(alwaysp->stmtsp(), body.neededStmts(alwaysp->stmtsp(), messages));
    }
    //! Use a new variable for each variable that the process writes, in these references
    void rename(AstAlways* alwaysp, const std::function<bool(const AstVarRef*)>& these) {
        std::unordered_map<const AstVar*, AstVar*> newps;
        alwaysp->foreach([&](const AstVarRef* refp) {
            if (refp->access().isWriteOrRW() && these(refp)) {
                newps.emplace(refp->varp(), nullptr);
            }
        });
        alwaysp->foreach([&](AstVarRef* refp) {
            const auto it = newps.find(refp->varp());
            if (it == newps.end() || !these(refp)) return;
            if (!it->second) {
                it->second = new AstVar{quietFileline(alwaysp->fileline()), VVarType::MODULETEMP,
                                        "__Vvalue" + cvtToStr(m_nexts++), refp->varp()};
                alwaysp->addHereThisAsNext(it->second);
            }
            refp->varp(it->second);
            refp->name(it->second->name());
        });
    }
    //! A message is no reason for a loop either. Verilator splits a process into independent
    //! parts, such that only some of them are in the loop, but a message may join these parts.
    void splitLoops(AstNetlist* rootp) {
        const std::unordered_set<const AstVar*> loopps = findLoops(true);
        std::vector<AstAlways*> alwaysps;
        for (const Block& block : m_blocks) {
            if (reportsLoop(block, loopps)) alwaysps.push_back(VN_AS(block.nodep, Always));
        }
        if (alwaysps.empty()) return;
        m_blocks.clear();
        m_writes.clear();
        for (AstAlways* const alwaysp : alwaysps) splitMessages(alwaysp);
        collect(rootp);
    }
    //! Whether something else drives a bit the block does. V3Tristate gives each process a
    //! variable of its own for a signal that it resolves.
    bool hasOtherDriver(const Block& block) const {
        const auto& signalps = block.bodyp->signalps();
        return std::any_of(signalps.begin(), signalps.end(), [&](AstVar* varp) {
            if (m_design.resolvedps.count(varp)) return false;
            const VIntervalSet<uint64_t>& bits = block.bodyp->written().at(varp);
            return !(bits.minus(m_sharedps.at(varp)) == bits);
        });
    }
    //! Drop the candidates whose value depends on the order of events. True if there is any.
    //! Verilog mostly has registers between its ports, and a latch that waits for events may be
    //! too late for a gated clock, so a loop through Verilog does not count here.
    bool dropCandidates() {
        const std::unordered_set<const AstVar*> loopps = findLoops(false);
        std::vector<Block*> dropps;
        for (Block& block : m_blocks) {
            if (!block.bodyp) continue;
            const auto& signalps = block.bodyp->signalps();
            // Without a latch, a loop settles whatever the order is
            if ((block.bodyp->latchp()
                 && std::any_of(signalps.begin(), signalps.end(),
                                [&](const AstVar* varp) { return loopps.count(varp); }))
                || hasOtherDriver(block)) {
                dropps.push_back(&block);
            }
        }
        for (Block* const blockp : dropps) blockp->bodyp.reset();
        return !dropps.empty();
    }
    //! Let the process assign a variable instead of a signal that it also reads, maybe through
    //! other logic, and give that to the signal at the end. No run then reads a value that a
    //! later assignment replaces, as it could where V3Coalesce makes one variable of a signal and
    //! its copy. A latch may first keep the initial value of the signal, so the variable gets
    //! that.
    void separateTargets(AstAlways* alwaysp, const std::vector<AstVar*>& varps,
                         const VarBits& written, bool latch) {
        if (varps.empty()) return;
        std::unordered_map<const AstVar*, AstVar*> nextps;
        for (AstVar* const varp : varps) {
            nextps.emplace(varp, new AstVar{alwaysp->fileline(), VVarType::MODULETEMP,
                                            "__Vnext" + cvtToStr(m_nexts++), varp});
        }
        alwaysp->foreach([&](AstVarRef* refp) {
            if (!refp->access().isWriteOrRW()) return;
            const auto it = nextps.find(refp->varp());
            if (it == nextps.end()) return;
            refp->replaceWith(new AstVarRef{refp->fileline(), it->second, VAccess::WRITE});
            VL_DO_DANGLING(refp->deleteTree(), refp);
        });
        for (AstVar* const varp : varps) {
            addSeparated(alwaysp, varp, nextps.at(varp), written.at(varp), latch);
        }
    }
    static void addSeparated(AstAlways* alwaysp, AstVar* varp, AstVar* nextp,
                             const VIntervalSet<uint64_t>& bits, bool latch) {
        FileLine* const flp = alwaysp->fileline();
        bits.foreach([&](uint64_t lo, uint64_t hi) {
            alwaysp->addStmtsp(new AstAssign{flp, bitsOf(flp, varp, VAccess::WRITE, lo, hi),
                                             bitsOf(flp, nextp, VAccess::READ, lo, hi)});
        });
        alwaysp->addHereThisAsNext(nextp);
        if (latch) {
            nextp->addNextHere(
                new AstInitial{flp, new AstAssign{flp, new AstVarRef{flp, nextp, VAccess::WRITE},
                                                  new AstVarRef{flp, varp, VAccess::READ}}});
        }
    }
    void convert(const Block& block, const std::unordered_set<const AstVar*>& loopps) {
        ++m_converted;
        AstAlways* const alwaysp = VN_AS(block.nodep, Always);
        const bool latch = block.bodyp->latchp();
        const auto& signalps = block.bodyp->signalps();
        // In the same order each time, as this numbers the new variables
        std::vector<AstVar*> varps;
        for (AstVar* const varp :
             std::set<AstVar*, AstVarLess>{signalps.begin(), signalps.end()}) {
            if ((loopps.count(varp) || block.bodyp->holds(varp))
                && !m_design.resolvedps.count(varp)) {
                varps.push_back(varp);
            }
        }
        separateTargets(alwaysp, varps, block.bodyp->written(), latch);
        makeComb(alwaysp, latch);
        if (alwaysp->sentreep()) alwaysp->sentreep()->unlinkFrBack()->deleteTree();
    }
    static void makeComb(AstAlways* alwaysp, bool latch) {
        replaceAssigns(alwaysp, [](FileLine* flp, AstNodeExpr* lhsp, AstNodeExpr* rhsp) {
            return new AstAssign{flp, lhsp, rhsp};
        });
        // The source has no word that says whether a latch is meant, and latches are already
        // reported, without variables that are only read after they were assigned
        FileLine* const flp = new FileLine{alwaysp->fileline()};
        flp->warnOff(latch ? V3ErrorCode::NOLATCH : V3ErrorCode::LATCH, true);
        alwaysp->fileline(flp);
        alwaysp->keyword(latch ? VAlwaysKwd::ALWAYS_LATCH : VAlwaysKwd::ALWAYS_STAR);
    }
    //! Let all logic print only what is new, also a concurrent assignment that calls a function
    void guardAllMessages() {
        for (AstNodeModule* const modp : m_design.moduleps) {
            for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
                AstAlways* const alwaysp = VN_CAST(nodep, Always);
                if (!alwaysp) continue;
                if (toProcess(alwaysp)) makeComb(alwaysp, false);
                if (alwaysp->keyword() == VAlwaysKwd::ALWAYS || !hasMessage(alwaysp)) continue;
                Inputs inputps = inputsOf(alwaysp);
                const auto it = m_inputps.find(alwaysp);
                if (it != m_inputps.end()) inputps.insert(it->second.begin(), it->second.end());
                // Logic without an input is evaluated once
                if (!inputps.empty()) guardMessages(alwaysp, inputps, m_reporting);
                ++m_reporting;
            }
        }
    }
    //! Report logic that stays event-driven on the way of a clock
    void checkClocks(const std::vector<AstNodeModule*>& topps) const {
        std::unordered_set<const AstNode*> lateps;
        for (const Block& block : m_blocks) {
            const auto it = m_design.processes.find(block.nodep);
            if (it != m_design.processes.end() && !block.isComb()
                && it->second.kind == Design::ProcessInfo::LOGIC) {
                lateps.insert(block.nodep);
            }
        }
        V3Stats::addStat("VHDL, processes without a clock that wait for events", lateps.size());
        if (!lateps.empty()) { TimingAudit{m_design, topps, &lateps}; }
    }

public:
    // CONSTRUCTORS
    CombProcesses(AstNetlist* rootp, Design& design, const std::vector<AstNodeModule*>& topps)
        : m_design{design} {
        collect(rootp);
        collectForeign(rootp);
        splitLoops(rootp);
        for (const auto& entry : m_writes) m_sharedps[entry.first] = sharedBits(entry.second);
        while (dropCandidates()) {}
        checkClocks(topps);
        const std::unordered_set<const AstVar*> loopps = findLoops(true);
        for (const Block& block : m_blocks) {
            if (block.bodyp) convert(block, loopps);
        }
        guardAllMessages();
        V3Stats::addStat("VHDL, processes made combinational", m_converted);
        V3Stats::addStat("VHDL, combinational processes with messages", m_reporting);
    }
    ~CombProcesses() = default;
};

}  // namespace

void auditTiming(const Design& design, const std::vector<AstNodeModule*>& topps) {
    TimingAudit{design, topps};
}

namespace {

using BitSet = VIntervalSet<uint64_t>;

BitSet common(const BitSet& a, const BitSet& b) { return a.minus(a.minus(b)); }

//! See dropDefaults
class DefaultDrops final {
    // TYPES
    //! An assignment that gives a resolved signal its default
    struct Default final {
        AstAssign* assignp;  // The assignment
        AstVar* varp;  // The signal
        BitSet bits;  // Bits it assigns
        BitSet set;  // Bits it gives another value than 'Z', as far as is known
        BitSet high;  // Bits it gives another value than 'Z' and '0'
    };

    // STATE
    const Design& m_design;  // What the lowering found
    std::vector<Default> m_defaults;  // The defaults, but for those that are all 'Z'
    std::unordered_set<const AstVar*> m_defaultVarps;  // Signals that have one
    VarBits m_driven;  // Bits with a driver
    VarBits m_held;  // Bits that a register, a latch or a process that waits drives
    VarBits m_pulled;  // Bits with a pull
    VarBits m_passed;  // Bits that a port without a driver gives its default

    // METHODS
    static BitSet wholeOf(const AstVar* varp) {
        return {0, static_cast<uint64_t>(std::max(varp->width(), 1))};
    }
    //! Visit what a statement or a pin writes of the resolved signals
    void eachWrite(const AstNode* nodep, const std::function<void(AstVar*, BitSet)>& f) const {
        const_cast<AstNode*>(nodep)->foreach([&](AstVarRef* refp) {
            bool exact = false;
            if (refp->access().isWriteOrRW() && m_design.resolvedps.count(refp->varp())) {
                f(refp->varp(), refBits(refp, exact));
            }
        });
    }
    void add(const AstNode* nodep, VarBits& to) const {
        eachWrite(nodep, [&](AstVar* varp, const BitSet& bits) { to[varp].add(bits); });
    }
    bool isIn(const AstNode* nodep, const VarBits& where) const {
        bool found = false;
        eachWrite(nodep, [&](AstVar* varp, const BitSet& bits) {
            const auto it = where.find(varp);
            if (it != where.end() && !common(bits, it->second).empty()) found = true;
        });
        return found;
    }
    void addDefault(AstAssign* assignp) {
        AstVarRef* const refp = VN_CAST(assignp->lhsp()->baseFromp(true), VarRef);
        // A variable has no driver
        if (!refp || !m_design.resolvedps.count(refp->varp())
            || !m_design.signalTypes.count(refp->varp())) {
            return;
        }
        bool exact = false;
        const BitSet bits = refBits(refp, exact);
        Default entry{assignp, refp->varp(), bits, bits, bits};
        AstConst* const constp = Lowering::foldStatic(assignp->rhsp());
        if (constp && exact) {
            BitSet released;
            BitSet low;
            bits.foreach([&](uint64_t lo, uint64_t hi) {
                for (uint64_t bit = lo; bit < hi; ++bit) {
                    const int from = static_cast<int>(bit - lo);
                    if (constp->num().bitIsZ(from)) released.add({bit, bit + 1});
                    if (constp->num().bitIs0(from)) low.add({bit, bit + 1});
                }
            });
            entry.set = bits.minus(released);
            entry.high = entry.set.minus(low);
        }
        if (constp) VL_DO_DANGLING(constp->deleteTree(), constp);
        if (entry.set.empty()) return;
        m_defaultVarps.insert(entry.varp);
        m_defaults.push_back(std::move(entry));
    }
    void addProcess(const AstNodeProcedure* procedurep) {
        if (VN_IS(procedurep, InitialStatic)) return;
        add(procedurep, m_driven);
        bool hasDefault = false;
        eachWrite(procedurep, [&](const AstVar* varp, const BitSet&) {
            if (m_defaultVarps.count(varp)) hasDefault = true;
        });
        if (!hasDefault) return;
        const auto it = m_design.processes.find(procedurep);
        const bool logic = it == m_design.processes.end()
                               ? VN_IS(procedurep, Always)
                               : it->second.kind == Design::ProcessInfo::ASSOCIATION
                                     || (it->second.kind == Design::ProcessInfo::LOGIC
                                         && !BodyVisitor{procedurep->stmtsp(), true}.latchp());
        if (!logic) add(procedurep, m_held);
    }
    //! Find what the ports connect
    void addPorts(AstNetlist* rootp, const std::vector<AstNodeModule*>& topps) {
        std::vector<AstPin*> pinps;
        rootp->foreach([&](AstCell* cellp) {
            for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
                if (pinp->exprp() && m_design.resolvedps.count(pinp->modVarp())) {
                    pinps.push_back(pinp);
                }
            }
        });
        // Something else may drive the inout ports of these
        for (AstNodeModule* const modp : outerModules(rootp, m_design, topps)) {
            for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
                AstVar* const varp = VN_CAST(nodep, Var);
                if (varp && varp->isInout()) m_driven[varp].add(wholeOf(varp));
            }
        }
        for (const auto& entry : m_design.foreigns) {  // And what Verilog modules can drive
            for (AstNode* nodep = entry.second.standInp->stmtsp(); nodep; nodep = nodep->nextp()) {
                AstVar* const varp = VN_CAST(nodep, Var);
                if (varp && varp->isWritable()) m_driven[varp].add(wholeOf(varp));
            }
        }
        for (std::size_t before = SIZE_MAX; before != m_driven.size() + m_pulled.size();) {
            before = m_driven.size() + m_pulled.size();
            for (AstPin* const pinp : pinps) {
                AstVar* const portp = pinp->modVarp();
                if (m_driven.count(portp)) add(pinp, m_driven);
                if (m_pulled.count(portp)) add(pinp, m_pulled);
                if (isIn(pinp, m_pulled)) m_pulled[portp].add(wholeOf(portp));
            }
        }
        for (std::size_t before = SIZE_MAX; before != m_passed.size();) {
            before = m_passed.size();
            for (AstPin* const pinp : pinps) {
                AstVar* const portp = pinp->modVarp();
                if (m_driven.count(portp)) continue;
                if (!m_defaultVarps.count(portp) && !m_passed.count(portp)) continue;
                add(pinp, m_passed);
            }
        }
    }
    //! A pull that only the port has, which V3Tristate would take for a strong driver
    void refuseWeakDefaults(AstNetlist* rootp) const {
        if (m_design.weakDefaultps.empty()) return;
        std::unordered_set<const AstVar*> writtenps;
        const auto add = [&](const AstNode* nodep) {
            nodep->foreach([&](const AstVarRef* refp) {
                if (refp->access().isWriteOrRW()) writtenps.insert(refp->varp());
            });
        };
        rootp->foreach([&](const AstNodeProcedure* procedurep) {
            if (!VN_IS(procedurep, InitialStatic)) add(procedurep);
        });
        rootp->foreach([&](const AstPin* pinp) { add(pinp); });
        rootp->foreach([&](const AstVar* varp) {
            if (!m_design.weakDefaultps.count(varp) || writtenps.count(varp)) return;
            unsupportedError(varp->fileline(), "default 'H' or 'L' of a port that nothing in the"
                                               " entity drives; assign it 'H' or 'L' for a pull");
        });
    }

public:
    // CONSTRUCTORS
    DefaultDrops(AstNetlist* rootp, const Design& design, const std::vector<AstNodeModule*>& topps)
        : m_design{design} {
        refuseWeakDefaults(rootp);
        rootp->foreach([&](AstInitialStatic* initialp) {
            initialp->foreach([&](AstAssign* assignp) { addDefault(assignp); });
        });
        if (m_defaults.empty()) return;
        for (const auto& pull : design.pulls) add(pull.first, m_pulled);
        rootp->foreach([&](const AstNodeProcedure* procedurep) { addProcess(procedurep); });
        addPorts(rootp, topps);
        for (const Default& entry : m_defaults) {
            BitSet driven = m_driven[entry.varp];
            driven.add(m_passed[entry.varp]);
            const BitSet undriven = entry.bits.minus(driven);
            if (undriven == entry.bits) continue;
            // A register starts released, and that reads as '0' too
            BitSet lost = common(entry.set, m_pulled[entry.varp]);
            lost.add(entry.high);
            if (!common(lost, m_held[entry.varp]).empty()) {
                unsupportedError(entry.assignp->fileline(),
                                 "default other than 'Z' of a register, a latch or a process that"
                                 " waits, for a signal that several may drive");
            } else if (!common(lost, undriven).empty()) {
                unsupportedError(entry.assignp->fileline(),
                                 "default of a signal that several may drive, but not all of it");
            }
            entry.assignp->unlinkFrBack()->deleteTree();
        }
    }
    ~DefaultDrops() = default;
};

}  // namespace

std::unordered_set<const AstVar*> latchedSignals(const AstNodeProcedure* procedurep) {
    const BodyVisitor body{procedurep->stmtsp(), true};
    std::unordered_set<const AstVar*> resultps;
    for (AstVar* const varp : body.signalps()) {
        if (!body.assigns(varp)) resultps.insert(varp);
    }
    return resultps;
}

void dropDefaults(AstNetlist* rootp, const Design& design,
                  const std::vector<AstNodeModule*>& topps) {
    DefaultDrops{rootp, design, topps};
}

void quietForeignRules(const std::vector<AstNodeModule*>& modules) {
    const auto quiet = [](AstNode* nodep, std::initializer_list<V3ErrorCode> codes) {
        FileLine* flp = nullptr;  // Another node may have the present one
        for (const V3ErrorCode code : codes) {
            if (nodep->fileline()->warnIsOff(code)) continue;
            if (!flp) flp = new FileLine{nodep->fileline()};
            flp->modifyWarnOff(code, true);
        }
        if (flp) nodep->fileline(flp);
    };
    for (AstNodeModule* const modp : modules) {
        // The name of the file is for the search with -y, which finds no VHDL
        quiet(modp, {V3ErrorCode::DECLFILENAME});
        modp->foreach([&](AstVar* varp) {
            // The result or a local variable of one call of a function, and other variables that
            // the source does not have
            if (sourceNameAt(varp->name()) == std::string::npos) {
                quiet(varp, {V3ErrorCode::UNDRIVEN, V3ErrorCode::UNUSEDSIGNAL});
            }
        });
        // A variable has no other kind of assignment. What loses the message is the assignment and
        // not the variable, as that may be a signal that Verilog assigns too.
        modp->foreach([&](AstAlways* alwaysp) {
            alwaysp->foreach([&](AstAssign* assignp) { quiet(assignp, {V3ErrorCode::BLKSEQ}); });
        });
    }
}

void makeCombProcesses(AstNetlist* rootp, Design& design,
                       const std::vector<AstNodeModule*>& topps) {
    CombProcesses{rootp, design, topps};
}

}  // namespace vhdlnative
