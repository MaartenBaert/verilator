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
#include "V3Graph.h"
#include "V3Stats.h"
#include "V3VhdlNativeLower.h"
#include "V3VhdlNativeLowerImpl.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vhdlnative {

static void noteClocked(Design::ClockedProcess& note, AstNodeStmt* bodyp,
                        const std::vector<AstVar*>& edgeps, int perEdge, int perClock);

void Lowering::lowerProcess(const Process& process) {
    VL_RESTORER(m_inProcess);
    m_inProcess = true;
    m_edgeAsLevel = false;
    m_edgeAsPrev = false;
    m_edgePrevVars.clear();
    // Tracked variable values hold only within one process
    struct VarValsScope final {
        std::map<std::string, ExprP>& vals;  // Process variable values, cleared on entry
        explicit VarValsScope(std::map<std::string, ExprP>& vals_)
            : vals{vals_} {
            vals.clear();
        }
        ~VarValsScope() { vals.clear(); }
    } varValsScope{m_varVals};
    // The process declarative part declares variables that hide module-level names
    LocalPart part{*this};
    emitProcessDecls(part, process);
    TimedStmts timed;
    if (process.hasSensitivity) findTimedStmts(process.body, timed);
    if (!process.hasSensitivity || process.equivalent || timed.delays) {
        if (timed.delays) auditNote(process.flp, "Synthesis ignores the delay of an assignment");
        lowerWaitProcess(process);
        return;
    }
    lowerSensitiveProcess(process, {});
}

void Lowering::lowerSensitiveProcess(const Process& process, const std::vector<AstVar*>& addedps) {
    std::vector<AstVar*> sensVars;
    if (!resolveProcessSensitivity(process, sensVars)) return;
    sensVars.insert(sensVars.end(), addedps.begin(), addedps.end());
    // A process runs on every event of its sensitivity list, so an edge call must not
    // become a constant. A whole-signal edge is the signal's level when it is the only
    // sensitivity; a signal-element event and multi-sensitivity edges compare with the
    // previous value, which needs the previous-value variables maintained below.
    std::size_t sensCount = sensVars.size() + process.sensitivityElems.size();
    for (const std::string& name : process.sensitivity) sensCount += isPartAlias(name);
    m_edgeAsLevel = sensCount == 1;
    m_edgeAsPrev = !m_edgeAsLevel;  // A process(all) may be sensitive to any number of signals
    if (addedps.empty() && lowerFlopIdiom(process, sensVars)) return;

    m_edges.clear();
    m_initial = false;
    m_varVals.clear();
    for (AstNodeExpr* const readp : m_externalReads) readp->deleteTree();
    m_externalReads.clear();
    m_recordExternals = true;
    m_prevTracked = true;
    AstNodeStmt* bodyp = lowerStmtList(process.body);
    m_prevTracked = false;
    m_recordExternals = false;
    const std::vector<Edge> edges = m_edges;
    m_edges.clear();
    // Record the current signal values for the next run's edge detection
    AstNodeStmt* initPrevsp = nullptr;
    for (const auto& entry : m_edgePrevVars) {
        AstNodeExpr* const lhsp = new AstVarRef{process.flp, entry.second, VAccess::WRITE};
        AstNodeExpr* const rhsp = new AstVarRef{process.flp, entry.first, VAccess::READ};
        initPrevsp = initPrevsp ? AstNode::addNext<AstNodeStmt, AstNodeStmt>(
                                      initPrevsp, new AstAssign{process.flp, lhsp, rhsp})
                                : new AstAssign{process.flp, lhsp, rhsp};
    }
    if (!m_edgePrevVars.empty() && bodyp && initPrevsp) {
        bodyp = AstNode::addNext(bodyp, initPrevsp->cloneTree(true));
    }
    m_initial = true;
    m_prevTracked = true;
    m_varVals.clear();
    AstNodeStmt* initp = lowerStmtList(process.body);
    m_prevTracked = false;
    m_initial = false;
    if (!m_edgePrevVars.empty() && initp && initPrevsp) {
        initp = AstNode::addNext(initp, initPrevsp);
        initPrevsp = nullptr;
    }
    if (initPrevsp) initPrevsp->deleteTree();

    if (process.sensitivityAll && bodyp) sensVars = bodySignals(bodyp);
    if (!process.sensitivityAll && !m_externalReads.empty()) {
        auditNote(process.flp,
                  "Process reads an object of another design unit that its"
                  " sensitivity list does not name",
                  true);
    }
    bool bad = false;
    for (const Edge& edge : edges) {
        if (std::find(sensVars.begin(), sensVars.end(), edge.varp) == sensVars.end()) {
            unsupportedError(process.flp, "clock edge on a signal outside the sensitivity list");
            bad = true;
        }
    }
    if (bad) {
        if (bodyp) bodyp->deleteTree();
        if (initp) initp->deleteTree();
        return;
    }

    AstSenItem* itemsp = nullptr;
    if (!buildProcessSensitivity(process, sensVars, edges, itemsp)) {
        if (bodyp) bodyp->deleteTree();
        if (initp) initp->deleteTree();
        return;
    }
    if (!process.sensitivityAll && addedps.empty()) {
        const std::vector<AstVar*> missingps = auditSensitivity(process, initp, sensVars, itemsp);
        if (!missingps.empty()) {
            if (itemsp) itemsp->deleteTree();
            if (bodyp) bodyp->deleteTree();
            if (initp) initp->deleteTree();
            m_edgePrevVars.clear();
            lowerSensitiveProcess(process, missingps);
            return;
        }
    }
    AstAlways* alwaysp = nullptr;
    if (bodyp && itemsp) {
        alwaysp = new AstAlways{process.flp, VAlwaysKwd::ALWAYS,
                                new AstSenTree{process.flp, itemsp}, bodyp};
        if (!edges.empty()) {
            std::vector<AstVar*> edgeps;
            for (const Edge& edge : edges) edgeps.push_back(edge.varp);
            noteClocked(m_designp->clockedProcesses[alwaysp], bodyp, edgeps, m_edgeAsPrev ? 2 : 1,
                        m_edgeAsPrev ? 1 : 0);
            if (std::any_of(edges.begin(), edges.end(),
                            [](const Edge& edge) { return edge.type == VEdgeType::ET_CHANGED; })) {
                auditNote(process.flp, "Process tests an event that is no clock edge");
            }
        }
        m_modp->addStmtsp(alwaysp);
    } else if (itemsp) {
        itemsp->deleteTree();
    } else if (bodyp) {
        bodyp->deleteTree();  // A process(all) that reads no signal never resumes
    }
    if (!initp) return;
    // VHDL executes a process once at time zero, before any sensitivity event, and the
    // initial combination is visible to the testbench after the first eval
    AstInitialStatic* const initialp = new AstInitialStatic{process.flp, initp};
    m_firstRuns.push_back(initialp);
    if (alwaysp && edges.empty()) m_designp->levelProcesses.emplace(alwaysp, initialp);
}

bool Lowering::resolveProcessSensitivity(const Process& process, std::vector<AstVar*>& sensVars) {
    for (const std::string& name : process.sensitivity) {
        if (isPartAlias(name)) continue;  // Its item is the part, as of an element
        Expr nameExpr{Expr::NAME};
        nameExpr.flp = process.flp;
        nameExpr.text = name;
        nameExpr.spelling = name;
        AstVar* const varp = lookupVar(nameExpr);
        if (!varp) {
            process.flp->v3error("VHDL: unknown signal '" + name + "' in a sensitivity list.");
            return false;
        }
        // A variable is not a signal, so it never becomes a sensitivity item
        if (!m_variables.count(varp)) sensVars.push_back(varp);
    }
    return true;
}

std::vector<AstVar*> Lowering::bodySignals(AstNodeStmt* bodyp) const {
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
    std::vector<AstVar*> signals;
    bodyp->foreachAndNext([&](AstVarRef* refp) {
        if (!refp->access().isReadOrRW() || m_variables.count(refp->varp())) return;
        if (timeps.count(refp)) return;
        if (seen.insert(refp->varp()).second) signals.push_back(refp->varp());
    });
    return signals;
}

bool Lowering::buildProcessSensitivity(const Process& process,
                                       const std::vector<AstVar*>& sensVars,
                                       const std::vector<Edge>& edges, AstSenItem*& itemsp) {
    for (AstVar* const varp : sensVars) {
        VEdgeType type = VEdgeType::ET_CHANGED;
        if (!m_edgeAsLevel && !m_edgeAsPrev) {
            for (const Edge& edge : edges) {
                if (edge.varp == varp) type = edge.type;
            }
        }
        AstSenItem* const itemp
            = new AstSenItem{process.flp, type, new AstVarRef{process.flp, varp, VAccess::READ}};
        itemsp = itemsp ? AstNode::addNext<AstSenItem, AstSenItem>(itemsp, itemp) : itemp;
    }
    // An element designator denotes a subelement signal: the process runs when that
    // element changes, so the element expression is its sensitivity item
    bool sensBad = false;
    for (const std::string& name : process.sensitivity) {
        if (!isPartAlias(name)) continue;
        AstNodeExpr* const exprp = lowerSignalName(process.flp, name);
        if (!exprp) {
            sensBad = true;
            break;
        }
        AstSenItem* const itemp = new AstSenItem{process.flp, VEdgeType::ET_CHANGED, exprp};
        itemsp = itemsp ? AstNode::addNext<AstSenItem, AstSenItem>(itemsp, itemp) : itemp;
    }
    for (const ExprP& elemp : process.sensitivityElems) {
        const Expr* namep = elemp.get();
        while (namep && namep->kind != Expr::NAME) namep = namep->a.get();
        if (namep && m_variables.count(lookupVar(*namep))) {
            process.flp->v3error("VHDL: sensitivity element '" + elemp->spelling
                                 + "' is not a signal.");
            sensBad = true;
            break;
        }
        AstNodeExpr* const exprp = elemp->kind == Expr::ATTR ? lowerExpr(*elemp, nullptr)
                                                             : lowerDesignator(*elemp, false);
        if (!exprp) {
            sensBad = true;
            break;
        }
        AstSenItem* const itemp = new AstSenItem{process.flp, VEdgeType::ET_CHANGED, exprp};
        itemsp = itemsp ? AstNode::addNext<AstSenItem, AstSenItem>(itemsp, itemp) : itemp;
    }
    // process(all) also runs when an object it reads in another unit changes
    for (AstNodeExpr* const readp : m_externalReads) {
        if (!process.sensitivityAll || sensBad) {
            readp->deleteTree();
            continue;
        }
        AstSenItem* const itemp = new AstSenItem{process.flp, VEdgeType::ET_CHANGED, readp};
        itemsp = itemsp ? AstNode::addNext<AstSenItem, AstSenItem>(itemsp, itemp) : itemp;
    }
    m_externalReads.clear();
    if (sensBad) {
        if (itemsp) itemsp->deleteTree();
        return false;
    }
    return true;
}

//! The clock of `rising_edge(clk)` or `clk'event and clk = '1'`, null for anything else
static const Expr* clockEdge(const Expr& expr, bool& rising) {
    if (expr.kind == Expr::INDEX && expr.a && expr.a->kind == Expr::NAME && expr.args.size() == 1
        && expr.args[0] && expr.args[0]->kind == Expr::NAME) {
        rising = expr.a->text == "rising_edge";
        return rising || expr.a->text == "falling_edge" ? expr.args[0].get() : nullptr;
    }
    if (expr.kind != Expr::BINARY || expr.text != "and") return nullptr;
    const bool eventFirst = expr.a->kind == Expr::ATTR;
    const Expr& event = eventFirst ? *expr.a : *expr.b;
    const Expr& level = eventFirst ? *expr.b : *expr.a;
    if (event.kind != Expr::ATTR || event.text != "event" || event.a->kind != Expr::NAME
        || level.kind != Expr::BINARY || level.text != "=" || level.a->kind != Expr::NAME
        || level.a->text != event.a->text || level.b->kind != Expr::CHAR_LIT
        || (level.b->charValue != '0' && level.b->charValue != '1')) {
        return nullptr;
    }
    rising = level.b->charValue == '1';
    return event.a.get();
}

//! The asynchronous-reset flip-flop idiom a process writes:
//! `if rst = <active> then <reset values> elsif rising_edge(clk) then <clocked> end if`.
//! Emitting it as an edge-triggered always puts the clock in the block's sensitivity,
//! where the scheduler keeps it, and the level test inside the body cannot be folded away.
bool Lowering::lowerFlopIdiom(const Process& process, const std::vector<AstVar*>& sensVars) {
    if (process.body.size() != 1 || !process.body[0]) return false;
    const Stmt& ifStmt = *process.body[0];
    if (ifStmt.kind != Stmt::IF || ifStmt.branches.size() != 2) return false;
    // The test and the edge are usually written in parentheses: `if (rst = '0') then`
    const auto unwrap = [](const Expr* exprp) {
        while (exprp && exprp->kind == Expr::PAREN && exprp->a) exprp = exprp->a.get();
        return exprp;
    };
    const Expr* const testp = unwrap(ifStmt.branches[0].first.get());  // `rst = '0'`
    const Expr* const edgep = unwrap(ifStmt.branches[1].first.get());  // See clockEdge
    if (!testp || !edgep) return false;
    bool rising = false;
    const Expr* const clockp = clockEdge(*edgep, rising);
    if (!clockp) return false;
    if (testp->kind != Expr::BINARY || (testp->text != "=" && testp->text != "/=") || !testp->a
        || !testp->b) {
        return false;
    }
    const Expr* namep = nullptr;
    const Expr* levelp = nullptr;
    if (unwrap(testp->a.get())->kind == Expr::NAME) {
        namep = unwrap(testp->a.get());
        levelp = unwrap(testp->b.get());
    } else if (unwrap(testp->b.get())->kind == Expr::NAME) {
        namep = unwrap(testp->b.get());
        levelp = unwrap(testp->a.get());
    } else {
        return false;
    }
    if (levelp->kind != Expr::CHAR_LIT || (levelp->charValue != '0' && levelp->charValue != '1')) {
        return false;
    }
    // The process must be sensitive to exactly the reset and the clock, so that those two
    // edges are all it can be woken by
    const std::string& resetName = namep->text;
    const std::string& clockName = clockp->text;
    if (process.sensitivity.size() != 2 || resetName == clockName
        || std::find(process.sensitivity.begin(), process.sensitivity.end(), resetName)
               == process.sensitivity.end()
        || std::find(process.sensitivity.begin(), process.sensitivity.end(), clockName)
               == process.sensitivity.end()) {
        return false;
    }
    Expr resetNameExpr{Expr::NAME};
    resetNameExpr.flp = process.flp;
    resetNameExpr.text = resetName;
    resetNameExpr.spelling = namep->spelling;
    AstVar* const resetVarp = lookupVar(resetNameExpr);
    Expr clockNameExpr{Expr::NAME};
    clockNameExpr.flp = process.flp;
    clockNameExpr.text = clockName;
    clockNameExpr.spelling = clockp->spelling;
    AstVar* const clockVarp = lookupVar(clockNameExpr);
    if (!resetVarp || !clockVarp) return false;
    // `rst = '0'` and `rst /= '1'` test the active level, `rst = '1'` and `rst /= '0'` the
    // other one
    const bool activeLow = (levelp->charValue == '0') == (testp->text == "=");
    // The edge test is the sensitivity now, so the branches never see it; an edge call
    // that remains in a branch is that signal's level on the edge
    m_edgeAsLevel = true;
    m_edgeAsPrev = false;
    m_initial = false;
    m_varVals.clear();
    AstNodeStmt* const clockedp = lowerStmtList(ifStmt.branches[1].second);
    AstNodeStmt* const resetp = lowerStmtList(ifStmt.branches[0].second);
    AstNodeExpr* const condp = lowerCond(*testp);
    if (!clockedp || !resetp || !condp) {
        if (clockedp) clockedp->deleteTree();
        if (resetp) resetp->deleteTree();
        if (condp) condp->deleteTree();
        return true;  // The failure is reported; the caller must not lower the body again
    }
    AstSenItem* itemsp
        = new AstSenItem{process.flp, rising ? VEdgeType::ET_POSEDGE : VEdgeType::ET_NEGEDGE,
                         new AstVarRef{process.flp, clockVarp, VAccess::READ}};
    itemsp = AstNode::addNext<AstSenItem, AstSenItem>(
        itemsp,
        new AstSenItem{process.flp, activeLow ? VEdgeType::ET_NEGEDGE : VEdgeType::ET_POSEDGE,
                       new AstVarRef{process.flp, resetVarp, VAccess::READ}});
    AstNodeStmt* const bodyp = new AstIf{process.flp, condp, resetp, clockedp};
    AstAlways* const alwaysp = new AstAlways{process.flp, VAlwaysKwd::ALWAYS,
                                             new AstSenTree{process.flp, itemsp}, bodyp};
    m_modp->addStmtsp(alwaysp);
    noteClocked(m_designp->clockedProcesses[alwaysp], bodyp, {clockVarp}, 0, 0);
    // A VHDL process runs once at time zero, when the clock has not had an edge: only a
    // reset that is already active assigns anything
    m_initial = true;
    m_varVals.clear();
    AstNodeStmt* const initp = lowerStmtList(process.body);
    m_initial = false;
    const std::vector<AstVar*> missingps = auditSensitivity(process, initp, sensVars, nullptr);
    if (!missingps.empty()) {
        // Reset values that change while the reset is active
        m_designp->clockedProcesses.erase(alwaysp);
        alwaysp->unlinkFrBack()->deleteTree();
        initp->deleteTree();
        lowerSensitiveProcess(process, missingps);
        return true;
    }
    if (initp) m_firstRuns.push_back(new AstInitialStatic{process.flp, initp});
    return true;
}

//######################################################################
// Timing audit
//
// VHDL simulates delta cycles and sensitivity lists, and synthesis neither. The two agree where
// every process is a function of what it is sensitive to, or a register whose clock and data do
// not change in an order that delta cycles decide. The audit reports what it cannot show to be
// so, which leaves false alarms, but not silence, where it knows too little.

//! The name of a variable as the source has it
static std::string sourceName(const AstVar* varp) {
    const std::string name = varp->prettyName();
    // As emitProcessDecls mangles it
    const std::string prefix = "__Vvar_";
    if (!VString::startsWith(name, prefix)) return varp->prettyNameQ();
    const std::size_t pos = name.find("__", prefix.size());
    return pos == std::string::npos ? varp->prettyNameQ() : "'" + name.substr(pos + 2) + "'";
}

//! Value of a condition as far as constants decide it: 0, 1, or -1 for unknown
static int constantCondition(const AstNodeExpr* exprp) {
    if (const AstConst* const constp = VN_CAST(exprp, Const)) {
        if (constp->num().isFourState() || constp->num().isDouble()) return -1;
        return constp->num().isEqZero() ? 0 : 1;
    }
    if (VN_IS(exprp, And) || VN_IS(exprp, LogAnd)) {
        const AstNodeBiop* const biopp = VN_AS(exprp, NodeBiop);
        const int lhs = constantCondition(biopp->lhsp());
        const int rhs = constantCondition(biopp->rhsp());
        // A wider And of two nonzero operands may be zero
        return lhs == 0 || rhs == 0 ? 0 : -1;
    }
    if (VN_IS(exprp, Or) || VN_IS(exprp, LogOr)) {
        const AstNodeBiop* const biopp = VN_AS(exprp, NodeBiop);
        const int lhs = constantCondition(biopp->lhsp());
        const int rhs = constantCondition(biopp->rhsp());
        return lhs == 1 || rhs == 1 ? 1 : lhs == 0 && rhs == 0 ? 0 : -1;
    }
    if (const AstLogNot* const notp = VN_CAST(exprp, LogNot)) {
        const int value = constantCondition(notp->lhsp());
        return value < 0 ? -1 : !value;
    }
    return -1;
}

//! Visit what a statement list reads, leaving out what a constant condition skips
static void foreachLiveRead(AstNode* nodep, const std::function<void(AstVarRef*)>& f) {
    for (; nodep; nodep = nodep->nextp()) {
        if (AstIf* const ifp = VN_CAST(nodep, If)) {
            const int value = constantCondition(ifp->condp());
            if (value < 0) foreachLiveRead(ifp->condp(), f);
            if (value != 0) foreachLiveRead(ifp->thensp(), f);
            if (value != 1) foreachLiveRead(ifp->elsesp(), f);
            continue;
        }
        if (AstVarRef* const refp = VN_CAST(nodep, VarRef)) {
            if (refp->access().isReadOrRW()) f(refp);
            continue;
        }
        for (AstNode* const childp :
             {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
            if (childp) foreachLiveRead(childp, f);
        }
    }
}

//! Record which signals clock a process, and whether it reads one of them apart from its edge.
//! `perEdge` references stand for each edge test, and `perClock` more for each signal.
static void noteClocked(Design::ClockedProcess& note, AstNodeStmt* bodyp,
                        const std::vector<AstVar*>& edgeps, int perEdge, int perClock) {
    std::map<AstVar*, int> expected;
    for (AstVar* const varp : edgeps) {
        if (expected.emplace(varp, perClock).second) note.clockps.push_back(varp);
        expected[varp] += perEdge;
    }
    bodyp->foreachAndNext([&](AstVarRef* refp) {
        const auto it = expected.find(refp->varp());
        if (it != expected.end() && refp->access().isReadOrRW()) --it->second;
    });
    for (const auto& entry : expected) note.readsClock |= entry.second < 0;
}

//! Whether running a process body again leaves what it drives alone: it only computes, and
//! no variable passes a value on to the next run
static bool isRepeatable(AstNodeStmt* bodyp);

std::vector<AstVar*> Lowering::auditSensitivity(const Process& process, AstNodeStmt* initp,
                                                const std::vector<AstVar*>& sensVars,
                                                const AstSenItem* itemsp) {
    if (!initp) return {};
    std::unordered_map<AstVar*, VIntervalSet<uint64_t>> listed;
    const auto range = [](AstVarRef* refp, bool& exact) {
        int lsb = 0;
        int width = 0;
        exact = selectedBits(refp, lsb, width);
        return VIntervalSet<uint64_t>{static_cast<uint64_t>(lsb),
                                      static_cast<uint64_t>(lsb) + std::max(width, 1)};
    };
    for (AstVar* const varp : sensVars) {
        listed[varp].add({0, static_cast<uint64_t>(std::max(varp->width(), 1))});
    }
    for (; itemsp; itemsp = VN_AS(itemsp->nextp(), SenItem)) {
        itemsp->foreach([&](const AstVarRef* refp) {
            bool exact = false;
            const auto bits = range(const_cast<AstVarRef*>(refp), exact);
            if (exact) listed[refp->varp()].add(bits);
        });
    }
    // Only the temporaries and variables of the process have an immediate assignment
    std::unordered_set<const AstVar*> ownps;
    std::unordered_set<const AstVar*> drivenps;
    initp->foreachAndNext([&](AstNodeAssign* assignp) {
        assignp->lhsp()->foreach([&](const AstVarRef* refp) {
            if (!refp->access().isWriteOrRW()) return;
            (VN_IS(assignp, Assign) ? ownps : drivenps).insert(refp->varp());
        });
    });
    std::vector<AstVar*> missingps;
    // With the edges of its clocks false, what is left of the body is what other events run
    foreachLiveRead(initp, [&](AstVarRef* refp) {
        AstVar* const varp = refp->varp();
        if (m_variables.count(varp) || ownps.count(varp) || varp->isParam()) return;
        // What an attribute keeps of a signal, which is reported as such
        if (VString::startsWith(varp->name(), "__Vhist_")) return;
        bool exact = false;
        if (range(refp, exact).minus(listed[varp]).empty()) return;
        if (std::find(missingps.begin(), missingps.end(), varp) == missingps.end()) {
            missingps.push_back(varp);
        }
    });
    if (missingps.empty()) return {};
    // A signal the process drives itself would make it run for ever
    const bool add = v3Global.opt.vhdlSynthTiming() && isRepeatable(initp)
                     && std::none_of(missingps.begin(), missingps.end(),
                                     [&](const AstVar* varp) { return drivenps.count(varp); });
    std::string names;
    for (const AstVar* const varp : missingps) {
        names += (names.empty() ? "" : ", ") + varp->prettyNameQ();
    }
    auditNote(process.flp,
              "Process reads " + names + ", missing from its sensitivity list; "
                  + (add ? "simulated as if listed, as synthesis does"
                         : "simulated as written, unlike synthesis"),
              true);
    if (!add) missingps.clear();
    return missingps;
}

void Lowering::auditConcurrent(FileLine* flp, AstNodeStmt* stmtp,
                               const std::set<std::string>& names) {
    std::set<const AstVar*> namedps;
    for (const std::string& name : names) namedps.insert(visibleVar(name));
    for (const AstVar* const varp : bodySignals(stmtp)) {
        if (varp->isParam() || namedps.count(varp)) continue;
        auditNote(flp,
                  "Concurrent statement reads " + varp->prettyNameQ()
                      + " only inside a subprogram, so VHDL does not run it when that changes;"
                        " simulated as if it did, as synthesis does",
                  true);
    }
}

Lowering::ScopeSave Lowering::saveScope() {
    ScopeSave saved;
    saved.scope = m_scope.snapshot();
    saved.consts = m_consts.snapshot();
    saved.preConsts = m_preConsts.snapshot();
    saved.realConsts = m_realConsts.snapshot();
    saved.types = m_types.snapshot();
    saved.ambiguousTypes = m_ambiguousTypes.snapshot();
    saved.ambiguousObjects = m_ambiguousObjects.snapshot();
    saved.ambiguousLiterals = m_ambiguousLiterals.snapshot();
    saved.useImported = m_useImported.snapshot();
    saved.objectFrom = m_objectFrom.snapshot();
    saved.constValues = m_constValues.snapshot();
    saved.constTypes = m_constTypes.snapshot();
    saved.enumConsts = m_enumConsts.snapshot();
    saved.subprograms = m_subprograms.snapshot();
    saved.components = m_components.snapshot();
    saved.stdUses = m_stdUses.snapshot();
    saved.aliases = m_aliases.snapshot();
    saved.imported = m_imported.snapshot();
    return saved;
}

void Lowering::restoreScope(const ScopeSave& saved) {
    m_actualTypes.clear();
    m_scope = saved.scope;
    m_consts = saved.consts;
    m_preConsts = saved.preConsts;
    m_realConsts = saved.realConsts;
    m_types = saved.types;
    m_ambiguousTypes = saved.ambiguousTypes;
    m_ambiguousObjects = saved.ambiguousObjects;
    m_ambiguousLiterals = saved.ambiguousLiterals;
    m_useImported = saved.useImported;
    m_objectFrom = saved.objectFrom;
    m_constValues = saved.constValues;
    m_constTypes = saved.constTypes;
    m_enumConsts = saved.enumConsts;
    m_subprograms = saved.subprograms;
    m_components = saved.components;
    m_stdUses = saved.stdUses;
    m_aliases = saved.aliases;
    m_imported = saved.imported;
}

//! Declare the types, constants and variables of a process declarative part
void Lowering::emitProcessDecls(LocalPart& part, const Process& process) {
    std::set<std::string> declared;
    importUses(process.uses);
    emitLocalTypes(part, process.decls, process.types, process.subprograms, declared);
    // An alias names a designator, which may be a signal the loop below declares
    for (const AliasDecl& alias : process.aliases) {
        if (!alias.hasSignature && declared.insert(alias.name).second) hideOuterName(alias.name);
        registerAlias(alias);
    }
    part.declared();
    for (const Decl& decl : process.decls) {
        hideOuterNames(decl, declared);
        if (decl.kind == Decl::CONSTANT) {
            emitModuleConstant(decl, "__Vprc_");
            part.declared();
            continue;
        }
        VType type;
        if (!resolveType(decl.type, type)) continue;
        if (rejectUnmodelledObject(type, decl.flp)) continue;
        for (const auto& name : decl.names) {
            if (!reserveName(name.first, name.second, decl.flp)) continue;
            // Mangle so the same variable name in two processes stays distinct
            const std::string mangled = "__Vvar_" + std::to_string(++m_varSeq) + "__" + name.first;
            AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, mangled, type.dtp};
            traceDeclared(varp);
            m_modp->addStmtsp(varp);
            m_actualTypes.clear();
            m_scope[name.first] = VarInfo{varp, type};
            m_variables.insert(varp);
            if (decl.kind == Decl::FILE) {
                // `open mode is name` opens the file when the process starts
                if (decl.init) {
                    if (AstNodeStmt* const openp
                        = makeFileOpen(decl.flp, varp, *decl.init, decl.fileMode)) {
                        m_modp->addStmtsp(new AstInitialStatic{decl.flp, openp});
                    }
                }
                continue;
            }
            emitInitialValue(m_modp, varp, type, decl.init.get());
        }
    }
    finishDeferredTypes();
    part.declared();
}

//! Register a declared name; a local declaration hides a name from a used package
bool Lowering::reserveName(const std::string& folded, const std::string& spelling, FileLine* flp) {
    m_actualTypes.clear();
    // A local declaration hides the use-visible names, and an ambiguity between them goes
    // with them (IEEE 1076-2008 12.4)
    declareName(folded);
    if (m_scope.count(folded) || m_consts.count(folded) || m_constValues.count(folded)
        || m_enumConsts.count(folded) || m_realConsts.count(folded) || m_types.count(folded)) {
        flp->v3error("VHDL: duplicate declaration of '" + spelling + "'.");
        return false;
    }
    return true;
}

//######################################################################
// Delayed signal assignments
//
// A driver keeps its pending transactions in a queue (IEEE 1076-2008 14.7.2), as only their
// times and values tell which of them a later assignment deletes. Each transaction has a fork
// that waits for its time and then drives the signal with what is due.

//! Lower an assignment with a delay. Each AstAssignDly it becomes has the number of femtoseconds
//! as its delay, for lowerDrivers.
AstNodeStmt* Lowering::lowerDelayedAssign(const Stmt& stmt) {
    if (!m_seqWait) stmt.flp->v3fatalSrc("findTimedStmts missed a delayed assignment");
    const DelayClause& delays = stmt.delays;
    const auto newAssign = [&](const Expr& value) {
        StmtP assignp = std::make_unique<Stmt>(Stmt::ASSIGN);
        assignp->flp = stmt.flp;
        assignp->target = cloneExpr(*stmt.target);
        assignp->value = cloneExpr(value);
        return assignp;
    };
    const Waveform& waveform = delays.waveforms[0];
    const VType time = timeType(stmt.flp);
    int64_t reject = 0;
    if (delays.reject && !valueConforms(time, *delays.reject, "pulse rejection limit")) {
        return nullptr;
    }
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
        AstNodeStmt* const assignsp = takePendingFor(lowerAssign(*newAssign(value), false));
        if (!assignsp) return true;
        stmtsp = AstNode::addNextNull(stmtsp, assignsp);
        if (first && isStatic && fs == 0) return true;  // Due in the next delta
        if (afterp && !valueConforms(time, *afterp, "delay")) return false;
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
    if (type.typeName == "character") return true;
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
    if (type.isVector() && type.typeName != "character") {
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
    m_designp->delayedValueps.insert(valuep);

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
            AstNodeExpr* const rhsZp = highZMask(rhsp, {});
            rhsZp->dtypep(bitsOf(rhsp->width()));
            set(highZp, rhsZp);
            clearHighZ(rhsp);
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
    if (drivenZp) add(initsp, assign(drivenZp, fill(width, false)));
    add(initsp, workerp);
    return initsp;
}

//! What a concurrent procedure call runs again on: the signals in the actuals of its formals
//! that it can read (IEEE 1076-2008 11.4). Null if there are none.
AstSenItem* Lowering::callSensitivity(const Expr& call) {
    const SubprogramRef* refp = nullptr;
    const SubprogramDecl* const subp = resolveCall(call, false, &refp);
    if (!subp) return nullptr;
    const auto slots = formalSlots(*subp);
    std::vector<AstNodeExpr*> signalps;
    for (std::size_t i = 0; i < call.args.size(); ++i) {
        const bool named = i < call.formalNames.size() && !call.formalNames[i].empty();
        for (std::size_t slot = 0; slot < slots.size(); ++slot) {
            if (named ? slots[slot].second != call.formalNames[i] : slot != i) continue;
            if (slots[slot].first->mode != PortMode::OUT) addWaitSignals(*call.args[i], signalps);
        }
    }
    AstSenItem* itemsp = nullptr;
    for (AstNodeExpr* const signalp : signalps) {
        itemsp = AstNode::addNextNull(itemsp,
                                      new AstSenItem{call.flp, VEdgeType::ET_CHANGED, signalp});
    }
    return itemsp;
}

//! A concurrent procedure call. One that takes time is the process it stands for (IEEE
//! 1076-2008 11.4); any other is one combinational process, so its locals are intermediates
//! and the signal actuals are driven continuously.
void Lowering::emitConcurrentCall(const Concurrent& stmt) {
    Process process;
    process.flp = stmt.flp;
    StmtP callStmt = std::make_unique<Stmt>(Stmt::CALL);
    callStmt->flp = stmt.flp;
    callStmt->value = cloneExpr(*stmt.value);
    process.body.push_back(std::move(callStmt));
    TimedStmts timed;
    findTimedStmts(process.body, timed);
    if (timed.waits || timed.bareWait || timed.delays) {
        process.hasSensitivity = true;
        process.equivalent = true;
        lowerProcess(process);
        return;
    }
    ++m_concurrentProc;
    AstNodeStmt* const callp = lowerProcedureCall(*stmt.value, true);
    --m_concurrentProc;
    if (!callp) return;
    AstAlways* const alwaysp = new AstAlways{stmt.flp, VAlwaysKwd::CONT_ASSIGN, nullptr, callp};
    m_modp->addStmtsp(alwaysp);
    m_concurrentCalls.insert(alwaysp);
}

//######################################################################
// Combinational processes
//
// A process that is a pure function of the signals it is sensitive to can be a combinational
// block, which the scheduler orders and runs without comparing each signal with its previous
// value. Its outputs then change together with its inputs rather than one delta later, so it
// also must not matter to the rest of the design when, within a time step, they change.

namespace {

using VarBits = std::unordered_map<AstVar*, VIntervalSet<uint64_t>>;

//! Bits of its variable a reference selects; `exact` is false when that is an upper bound
VIntervalSet<uint64_t> refBits(AstVarRef* refp, bool& exact) {
    int lsb = 0;
    int width = 0;
    exact = selectedBits(refp, lsb, width);
    return {static_cast<uint64_t>(lsb), static_cast<uint64_t>(lsb) + std::max(width, 1)};
}

//######################################################################
// Follow a process body in execution order, to find what it reads before assigning it and what
// some path leaves unassigned

class CombBodyVisitor final : public VNVisitorConst {
    // STATE
    const bool m_auditing;  // Look at the logic only, and leave out what never runs
    bool m_pure = true;  // The body only computes and assigns
    bool m_inTarget = false;  // Under the target of an assignment
    std::vector<AstVarRef*> m_targetps;  // References the current assignment writes
    std::vector<VarBits> m_assigned;  // Bits assigned on the current path, by enclosing branch
    std::unordered_set<AstVar*> m_signalps;  // Signals the body drives
    std::unordered_set<AstVar*> m_variableps;  // Variables and temporaries the body assigns
    std::unordered_set<AstVar*> m_readps;  // Everything the body reads
    VarBits m_written;  // Bits the body may assign
    VarBits m_early;  // Bits the body may read before assigning them

    // METHODS
    //! Bits every branch assigns are assigned after the statement
    void mergeBranches(std::vector<VarBits>& branches) {
        for (const auto& entry : branches.front()) {
            VIntervalSet<uint64_t> common = entry.second;
            for (std::size_t i = 1; i < branches.size(); ++i) {
                const auto it = branches[i].find(entry.first);
                if (it == branches[i].end()) {
                    common = {};
                    break;
                }
                common = common.minus(common.minus(it->second));
            }
            if (!common.empty()) m_assigned.back()[entry.first].add(common);
        }
    }
    VarBits iterateBranch(AstNode* nodep) {
        m_assigned.emplace_back();
        iterateAndNextConstNull(nodep);
        VarBits result = std::move(m_assigned.back());
        m_assigned.pop_back();
        return result;
    }

    // VISITORS
    void visit(AstVarRef* nodep) override {
        if (nodep->access().isWriteOrRW()) {
            if (!m_inTarget) m_pure = false;
            m_targetps.push_back(nodep);
            return;
        }
        m_readps.insert(nodep->varp());
        bool exact = false;
        VIntervalSet<uint64_t> bits = refBits(nodep, exact);
        for (const VarBits& assigned : m_assigned) {
            const auto it = assigned.find(nodep->varp());
            if (it != assigned.end()) bits = bits.minus(it->second);
        }
        if (!bits.empty()) m_early[nodep->varp()].add(bits);
    }
    void visit(AstNodeAssign* nodep) override {
        if (nodep->timingControlp() || !(VN_IS(nodep, Assign) || VN_IS(nodep, AssignDly))) {
            m_pure = false;
            return;
        }
        iterateConst(nodep->rhsp());
        {
            VL_RESTORER(m_inTarget);
            m_inTarget = true;
            iterateConst(nodep->lhsp());
        }
        for (AstVarRef* const refp : m_targetps) {
            AstVar* const varp = refp->varp();
            (VN_IS(nodep, AssignDly) ? m_signalps : m_variableps).insert(varp);
            bool exact = false;
            const VIntervalSet<uint64_t> bits = refBits(refp, exact);
            m_written[varp].add(bits);
            if (exact) m_assigned.back()[varp].add(bits);
        }
        m_targetps.clear();
    }
    void visit(AstIf* nodep) override {
        const int value = m_auditing ? constantCondition(nodep->condp()) : -1;
        if (value >= 0) {
            iterateAndNextConstNull(value ? nodep->thensp() : nodep->elsesp());
            return;
        }
        iterateConst(nodep->condp());
        std::vector<VarBits> branches;
        branches.push_back(iterateBranch(nodep->thensp()));
        branches.push_back(iterateBranch(nodep->elsesp()));
        mergeBranches(branches);
    }
    void visit(AstCase* nodep) override {
        iterateConst(nodep->exprp());
        // The choices cover every value of the selector (IEEE 1076-2008 10.9)
        std::vector<VarBits> branches;
        for (AstCaseItem* itemp = nodep->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), CaseItem)) {
            branches.push_back(iterateBranch(itemp->stmtsp()));
        }
        mergeBranches(branches);
    }
    void visit(AstLoop* nodep) override {
        iterateBranch(nodep->stmtsp());  // May run no iteration
    }
    void visit(AstLoopTest* nodep) override { iterateConst(nodep->condp()); }
    void visit(AstNodeStmt* nodep) override {
        // A message, or the end of the simulation, is no logic
        if (m_auditing && (VN_IS(nodep, Display) || VN_IS(nodep, Stop) || VN_IS(nodep, Finish))) {
            return;
        }
        m_pure = false;
    }
    void visit(AstConst* nodep) override {
        if (nodep->num().hasZ()) m_pure = false;  // Tristate driver
    }
    void visit(AstBufIf1*) override { m_pure = false; }  // Tristate driver
    void visit(AstNode* nodep) override {
        // The signal an external name denotes is not known yet
        if (!nodep->isPure() || !nodep->isPredictOptimizable() || VN_IS(nodep, ParseRef)) {
            m_pure = false;
        }
        iterateChildrenConst(nodep);
    }

public:
    // CONSTRUCTORS
    explicit CombBodyVisitor(AstNode* stmtsp, bool auditing = false)
        : m_auditing{auditing} {
        m_assigned.emplace_back();
        iterateAndNextConstNull(stmtsp);
    }
    ~CombBodyVisitor() override = default;

    // ACCESSORS
    const std::unordered_set<AstVar*>& signalps() const { return m_signalps; }
    const std::unordered_set<AstVar*>& variableps() const { return m_variableps; }
    const VarBits& written() const { return m_written; }
    const VarBits& early() const { return m_early; }
    bool isPure() const { return m_pure; }
    //! A signal that some path leaves as it is, null if none
    AstVar* latchp() const {
        const VarBits& assigned = m_assigned.back();
        for (AstVar* const varp : m_signalps) {
            const auto it = assigned.find(varp);
            if (it == assigned.end() || !m_written.at(varp).minus(it->second).empty()) return varp;
        }
        return nullptr;
    }
    //! A variable that is read before it is assigned, and so keeps its value, null if none
    AstVar* storagep() const {
        for (AstVar* const varp : m_variableps) {
            if (m_early.count(varp)) return varp;
        }
        return nullptr;
    }

    //! Whether each run computes every signal it drives anew from what other statements drive
    bool isFunction() const {
        if (!m_pure) return false;
        const VarBits& assigned = m_assigned.back();
        for (AstVar* const varp : m_signalps) {
            if (varp->direction().isInout() || m_variableps.count(varp) || m_readps.count(varp)) {
                return false;
            }
            const auto it = assigned.find(varp);
            if (it == assigned.end()) return false;
            if (!m_written.at(varp).minus(it->second).empty()) return false;  // Latch
        }
        return std::none_of(m_variableps.begin(), m_variableps.end(),
                            [this](AstVar* varp) { return m_early.count(varp); });
    }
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
    enum class Kind : uint8_t { COMB, REGISTER, PIN };
    //! A statement of a module, or a port association with an expression
    struct Block final {
        Kind kind = Kind::COMB;
        AstNode* nodep = nullptr;  // The statement
        std::vector<AstVar*> clockps;  // Clocks of a register
        std::vector<AstVar*> asyncps;  // Other signals that resume a register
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
            asyncps = old.asyncps;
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
    struct Module final {
        std::vector<Block> blocks;  // Statements that drive something
        std::vector<Port> instances;  // Instances of modules of this frontend
        std::vector<AstVar*> outsideps;  // Input ports, and signals timed statements drive
    };
    //! A block of one instance, with its signals replaced by nets
    struct Node final {
        const Block* blockp;
        int instance;  // Index of the instance
        std::vector<int> clocks;
        std::vector<int> asyncs;
        std::vector<int> reads;
        std::vector<int> writes;
        std::vector<std::pair<int, VIntervalSet<uint64_t>>> readRanges;
        std::vector<std::pair<int, VIntervalSet<uint64_t>>> writeRanges;
    };
    //! When a net may change in a time step
    struct Arrival final {
        int source = -1;  // Net of the clock or input that starts it
        int depth = 0;  // Deltas since
        bool mixed = false;  // From several sources, or over paths of different length
        bool constant = false;  // Never changes
        bool operator==(const Arrival& that) const {
            return source == that.source && depth == that.depth && mixed == that.mixed
                   && constant == that.constant;
        }
    };

    // STATE
    const Design& m_design;  // What the lowering found
    std::map<std::string, AstNodeModule*> m_moduleps;  // Modules by name
    std::unordered_map<const AstVar*, AstNodeModule*> m_ownerps;  // Module declaring a variable
    std::unordered_map<AstNodeModule*, Module> m_modules;  // Summary of each module
    std::vector<int> m_parent;  // Union-find of the nets
    std::vector<AstVar*> m_varps;  // A variable of each net
    std::vector<bool> m_outside;  // The net changes from outside the design, or by time
    std::map<std::pair<int, AstVar*>, int> m_nets;  // Net of a variable of an instance
    std::vector<Node> m_nodes;  // Blocks of all instances
    int m_instances = 0;  // Number of instances so far
    std::vector<std::string> m_names;  // Hierarchical name of each instance, empty for a top
    // Statement and text of each report -> first instance, number of instances
    std::map<std::pair<const AstNode*, std::string>, std::pair<std::string, int>> m_reports;
    std::vector<std::pair<const AstNode*, std::string>> m_reportOrder;  // Keys of m_reports
    std::vector<std::vector<int>> m_drivers;  // Nodes driving each net
    std::vector<std::vector<int>> m_readers;  // Nodes reading each net
    std::vector<Arrival> m_arrivals;  // Of each net
    std::vector<uint8_t> m_state;  // Of each net while finding m_arrivals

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
    void addAlways(Module& module, AstAlways* alwaysp) {
        if (isTimed(alwaysp)) {
            alwaysp->foreach([&](const AstVarRef* refp) {
                if (refp->access().isWriteOrRW()) module.outsideps.push_back(refp->varp());
            });
            return;
        }
        Block block;
        block.nodep = alwaysp;
        if (alwaysp->sentreep() && !m_design.levelProcesses.count(alwaysp)) {
            block.kind = Kind::REGISTER;
            std::vector<AstVar*> triggerps;
            bool edge = false;
            for (AstSenItem* itemp = alwaysp->sentreep()->sensesp(); itemp;
                 itemp = VN_AS(itemp->nextp(), SenItem)) {
                edge |= itemp->edgeType() != VEdgeType::ET_CHANGED;
            }
            const auto it = m_design.clockedProcesses.find(alwaysp);
            for (AstSenItem* itemp = alwaysp->sentreep()->sensesp(); itemp;
                 itemp = VN_AS(itemp->nextp(), SenItem)) {
                const bool changed = itemp->edgeType() == VEdgeType::ET_CHANGED;
                itemp->foreach([&](AstVarRef* refp) {
                    AstVar* const varp = refp->varp();
                    // Without a note all that may be a clock is taken for one
                    const bool clock = it != m_design.clockedProcesses.end()
                                           ? std::count(it->second.clockps.begin(),
                                                        it->second.clockps.end(), varp)
                                           : !edge || !changed;
                    (clock ? block.clockps : block.asyncps).push_back(varp);
                });
            }
            addRefs(block, alwaysp->stmtsp());
            // A note tells the edge of a clock from its level
            if (it == m_design.clockedProcesses.end() || !it->second.readsClock) {
                const std::vector<AstVar*> clockps = block.clockps;
                block.remove([&](AstVar* varp) {
                    return std::count(clockps.begin(), clockps.end(), varp) != 0;
                });
            }
        } else {
            addRefs(block, alwaysp->stmtsp());
            if (alwaysp->sentreep() || alwaysp->keyword() == VAlwaysKwd::ALWAYS_LATCH) {
                auditBody(alwaysp);
            }
        }
        if (!block.writeps.empty()) module.blocks.push_back(std::move(block));
    }
    //! Report a process without a clock that is not a function of what it reads
    static void auditBody(AstAlways* alwaysp) {
        const CombBodyVisitor body{alwaysp->stmtsp(), true};
        if (!body.isPure()) {
            alwaysp->v3warn(VHDLAUDIT, "Process without a clock holds statements that the audit"
                                       " cannot follow");
        } else if (const AstVar* const latchp = body.latchp()) {
            alwaysp->v3warn(VHDLAUDIT, "Process without a clock does not assign "
                                           << latchp->prettyNameQ()
                                           << " on every path, which infers a latch");
        } else if (const AstVar* const storagep = body.storagep()) {
            alwaysp->v3warn(VHDLAUDIT, "Process without a clock reads variable "
                                           << sourceName(storagep)
                                           << " before assigning it, so it keeps a value");
        }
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
            Block block;
            block.kind = Kind::PIN;
            block.nodep = pinp;
            pinp->exprp()->foreach([&](AstVarRef* pinRefp) {
                if (pinRefp->varp()->isParam()) return;
                int lsb = 0;
                int width = 0;
                const bool exact = selectedBits(pinRefp, lsb, width);
                block.readBits += width;
                // An index is read in either direction
                const bool actual = pinRefp->access().isWriteOrRW();
                bool same = false;
                const VIntervalSet<uint64_t> bits = refBits(pinRefp, same);
                if (actual && portp->isWritable()) {
                    block.addWrite(pinRefp->varp(), bits);
                } else {
                    block.addRead(pinRefp->varp(), bits);
                }
                if (!exact) block.readBits += 2;
            });
            port.pins.emplace_back(portp, std::move(block));
        }
        if (!known) {
            cellp->v3warn(VHDLAUDIT, "Instance " << cellp->prettyNameQ()
                                                 << " of a module in another language is not part"
                                                    " of the audit");
            return;
        }
        module.instances.push_back(std::move(port));
    }
    void collect(AstNodeModule* modp) {
        Module& module = m_modules[modp];
        // Statements that drive each bit of a signal, and that use each variable
        std::unordered_map<AstVar*, std::vector<std::pair<AstNode*, VIntervalSet<uint64_t>>>>
            drives;
        std::unordered_map<AstVar*, std::set<AstNode*>> users;
        std::unordered_set<AstVar*> immediateps;  // Assigned in a process at once
        std::unordered_set<AstVar*> temporaryps;  // Assigned at once
        for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            if (AstVar* const varp = VN_CAST(nodep, Var)) {
                m_ownerps[varp] = modp;
                continue;
            }
            if (AstCell* const cellp = VN_CAST(nodep, Cell)) {
                addCell(module, cellp);
                cellp->foreach([&](AstVarRef* refp) { users[refp->varp()].insert(nodep); });
                for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
                    if (!pinp->exprp() || !pinp->modVarp() || !pinp->modVarp()->isWritable()) {
                        continue;
                    }
                    pinp->exprp()->foreach([&](AstVarRef* refp) {
                        bool exact = false;
                        if (refp->access().isWriteOrRW()) {
                            drives[refp->varp()].emplace_back(pinp, refBits(refp, exact));
                        }
                    });
                }
                continue;
            }
            if (VN_IS(nodep, InitialStatic)) continue;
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
                        drives[refp->varp()].emplace_back(nodep, refBits(refp, exact));
                    }
                });
            });
            nodep->foreach([&](AstVarRef* refp) { users[refp->varp()].insert(nodep); });
            if (alwaysp) {
                addAlways(module, alwaysp);
            } else if (VN_IS(nodep, Initial)) {
                if (!isTimed(nodep)) continue;
                nodep->foreach([&](const AstVarRef* refp) {
                    if (refp->access().isWriteOrRW()) module.outsideps.push_back(refp->varp());
                });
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
        for (AstVar* const varp : immediateps) {
            if (users[varp].size() < 2) continue;
            varp->v3warn(VHDLAUDIT, "Shared variable " << varp->prettyNameQ()
                                                       << " is used by several processes, whose"
                                                          " order VHDL does not define");
        }
        for (const auto& entry : drives) {
            if (users.count(entry.first) && immediateps.count(entry.first)) continue;
            VIntervalSet<uint64_t> seen;
            std::unordered_map<AstNode*, VIntervalSet<uint64_t>> perDriver;
            for (const auto& drive : entry.second) perDriver[drive.first].add(drive.second);
            for (const auto& drive : perDriver) {
                if (!(drive.second.minus(seen) == drive.second)) {
                    entry.first->v3warn(VHDLAUDIT, "Signal " << entry.first->prettyNameQ()
                                                             << " has several drivers");
                    break;
                }
                seen.add(drive.second);
            }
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
        for (const Block& block : module.blocks) {
            m_nodes.push_back({&block,
                               instance,
                               nets(block.clockps),
                               nets(block.asyncps),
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
                Node node{&pin.second,
                          instance,
                          {},
                          {},
                          nets(pin.second.readps),
                          nets(pin.second.writeps),
                          {},
                          {}};
                addRanges(node);
                const int inner = net(child, port.modp, pin.first);
                const uint64_t width = std::max(pin.first->width(), 1);
                (pin.first->isWritable() ? node.readRanges : node.writeRanges)
                    .emplace_back(inner, VIntervalSet<uint64_t>{0, width});
                (pin.first->isWritable() ? node.reads : node.writes).push_back(inner);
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
            result.mixed = true;
            return result;
        }
        m_state[net] = 1;
        Arrival found;
        found.constant = true;
        const auto join = [&found](const Arrival& that) {
            if (that.constant) return;
            if (found.constant) {
                found = that;
            } else if (!(found == that)) {
                found.mixed = true;
            }
        };
        if (m_outside[net]) join({net, 0, false, false});
        for (const int index : m_drivers[net]) {
            const Node& node = m_nodes[index];
            if (node.blockp->kind == Kind::REGISTER) {
                join({node.clocks.empty() ? net : node.clocks[0], 1, node.clocks.size() > 1,
                      false});
                continue;
            }
            for (const int read : node.reads) {
                if (read == net) {
                    found.mixed = true;
                    found.constant = false;
                    continue;
                }
                Arrival next = arrival(read);
                if (node.blockp->kind == Kind::COMB) ++next.depth;
                join(next);
            }
        }
        if (m_state[net] == 1 && m_arrivals[net].mixed) found.mixed = true;
        if (found.mixed) found.constant = false;
        m_state[net] = 2;
        m_arrivals[net] = found;
        return m_arrivals[net];
    }

    //! Mark each net that logic without a clock computes from a marked one
    void spread(std::vector<bool>& marked, std::vector<int> todo, int clock) {
        while (!todo.empty()) {
            const int from = todo.back();
            todo.pop_back();
            for (const int index : m_readers[from]) {
                const Node& node = m_nodes[index];
                if (node.blockp->kind == Kind::REGISTER
                    && (clock < 0 || !std::count(node.asyncs.begin(), node.asyncs.end(), from))) {
                    continue;
                }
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
        const auto pair = m_reports.emplace(key, std::make_pair(m_names[node.instance], 0));
        if (pair.second) m_reportOrder.push_back(key);
        ++pair.first->second.second;
    }
    void flushReports() {
        for (const auto& key : m_reportOrder) {
            const auto& where = m_reports.at(key);
            std::string text = key.second;
            if (!where.first.empty()) {
                text += "; in instance '" + where.first + "'";
                if (where.second > 1) text += " and " + std::to_string(where.second - 1) + " more";
            }
            key.first->v3warn(VHDLCLOCK, text);
        }
    }
    std::string name(int net) const { return sourceName(m_varps[net]); }

    //! Report the logic of a derived clock that may give it extra edges
    void auditClockLogic(int clock) {
        std::vector<int> todo{clock};
        std::set<int> seen{clock};
        while (!todo.empty()) {
            const int at = todo.back();
            todo.pop_back();
            const bool several = m_drivers[at].size() > 1;
            for (const int index : m_drivers[at]) {
                const Node& node = m_nodes[index];
                if (node.blockp->kind == Kind::REGISTER) continue;
                std::set<int> sources;
                for (const int read : node.reads) {
                    if (!isConstant(read)) sources.insert(read);
                }
                if (several || sources.size() > 1
                    || (node.blockp->kind == Kind::COMB && node.blockp->readBits > 1)) {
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
        spread(marked, todo, clock);
        for (const Node& node : m_nodes) {
            if (!std::count(node.clocks.begin(), node.clocks.end(), clock)) continue;
            std::vector<int> samples = node.reads;
            samples.insert(samples.end(), node.asyncs.begin(), node.asyncs.end());
            const auto it = std::find_if(samples.begin(), samples.end(),
                                         [&](int read) { return marked[read]; });
            if (it == samples.end()) continue;
            report(node, "Register on derived clock " + name(clock) + " samples " + name(*it)
                             + ", which is not driven from that clock alone; delta cycles decide"
                               " whether it gets the old or the new value");
        }
    }
    void audit() {
        const std::size_t nets = m_parent.size();
        m_drivers.resize(nets);
        m_readers.resize(nets);
        m_arrivals.resize(nets);
        m_state.assign(nets, 0);
        std::set<int> clocks;
        for (std::size_t i = 0; i < m_nodes.size(); ++i) {
            Node& node = m_nodes[i];
            for (std::vector<int>* const listp :
                 {&node.clocks, &node.asyncs, &node.reads, &node.writes}) {
                for (int& net : *listp) net = find(net);
                std::sort(listp->begin(), listp->end());
                listp->erase(std::unique(listp->begin(), listp->end()), listp->end());
            }
            for (const int net : node.writes) m_drivers[net].push_back(i);
            for (const int net : node.reads) m_readers[net].push_back(i);
            for (const int net : node.asyncs) {
                if (!std::count(node.reads.begin(), node.reads.end(), net)) {
                    m_readers[net].push_back(i);
                }
            }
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
        spread(marked, todo, -1);
        for (const Node& node : m_nodes) {
            if (node.blockp->kind != Kind::REGISTER) continue;
            for (const int read : node.reads) {
                if (!marked[read]) continue;
                report(node, "Register samples " + name(read)
                                 + ", which is or depends on the level of a clock");
                break;
            }
            for (const int async : node.asyncs) {
                if (!arrival(async).mixed) continue;
                report(node, "Asynchronous control " + name(async)
                                 + " is the output of logic, which may pulse"
                                   " between delta cycles");
            }
        }
        for (const int clock : clocks) {
            if (!isPrimary(clock)) auditDerivedClock(clock);
        }
        flushReports();
        auditLoops();
    }
    //! Report logic without a clock that feeds itself, first by net, then by bit of those nets
    void auditLoops() {
        const std::vector<uint32_t> nets = loops([](int) { return true; }, false);
        const auto inLoop = [&](int net) { return nets[net] != 0; };
        if (std::none_of(nets.begin(), nets.end(), [](uint32_t color) { return color; })) return;
        std::set<uint32_t> reported;
        const std::vector<uint32_t> colors = loops(inLoop, true);
        for (std::size_t i = 0; i < colors.size(); ++i) {
            if (!colors[i] || !reported.insert(colors[i]).second) continue;
            m_varps[i]->v3warn(VHDLAUDIT, "Signal " << sourceName(m_varps[i])
                                                    << " may depend on itself without a clock"
                                                       " between");
        }
    }
    //! The loop each net is on, 0 if none
    std::vector<uint32_t> loops(const std::function<bool(int)>& wanted, bool byBit) {
        V3Graph graph;
        std::map<std::pair<int, uint64_t>, V3GraphVertex*> vertexps;
        const auto each = [&](const std::vector<std::pair<int, VIntervalSet<uint64_t>>>& ranges,
                              const std::function<void(V3GraphVertex*)>& f) {
            for (const auto& range : ranges) {
                const int net = find(range.first);
                if (!wanted(net)) continue;
                const uint64_t bits
                    = byBit ? static_cast<uint64_t>(std::max(m_varps[net]->width(), 1)) : 1;
                for (uint64_t bit = 0; bit < bits; ++bit) {
                    if (byBit && range.second.minus({bit, bit + 1}) == range.second) continue;
                    V3GraphVertex*& vtxp = vertexps[std::make_pair(net, bit)];
                    if (!vtxp) vtxp = new V3GraphVertex{&graph};
                    f(vtxp);
                }
            }
        };
        for (const Node& node : m_nodes) {
            if (node.blockp->kind == Kind::REGISTER) continue;
            V3GraphVertex* const nodeVtxp = new V3GraphVertex{&graph};
            each(node.readRanges,
                 [&](V3GraphVertex* vtxp) { new V3GraphEdge{&graph, vtxp, nodeVtxp, 1}; });
            each(node.writeRanges,
                 [&](V3GraphVertex* vtxp) { new V3GraphEdge{&graph, nodeVtxp, vtxp, 1}; });
        }
        graph.stronglyConnected(&V3GraphEdge::followAlwaysTrue);
        std::vector<uint32_t> result(m_parent.size(), 0);
        for (const auto& entry : vertexps) {
            if (entry.second->color()) result[entry.first.first] = entry.second->color();
        }
        return result;
    }

public:
    // CONSTRUCTORS
    TimingAudit(AstNetlist* rootp, const Design& design, const std::vector<AstNodeModule*>& topps)
        : m_design{design} {
        const FileLine* const flp = topps.empty() ? nullptr : topps.front()->fileline();
        if (!flp
            || (flp->warnIsOff(V3ErrorCode::VHDLAUDIT)
                && flp->warnIsOff(V3ErrorCode::VHDLCLOCK))) {
            return;
        }
        for (AstNodeModule* const modp : rootp->modulespList()) m_moduleps[modp->name()] = modp;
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
        audit();
    }
    ~TimingAudit() = default;
};

//######################################################################
// Find and convert the combinational processes of the whole design

class CombProcesses final {
    // TYPES
    //! A statement of a module, or a port association, which connects like an assignment
    struct Block final {
        AstNode* nodep;  // The statement or pin
        AstInitialStatic* initp = nullptr;  // The time-zero run of a level-sensitive process
        std::unique_ptr<CombBodyVisitor> bodyp;  // Set while the process is a candidate
        bool comb = false;  // Combinational as emitted
        bool event = false;  // An event resumes it
        bool timed = false;  // A delay resumes it, or it runs once after time zero starts
        bool delta = false;  // A delay that may be zero resumes it
        bool observer = false;  // Every event of what it reads matters
        std::vector<AstVar*> triggerps;  // Signals whose events resume it
        std::vector<AstVar*> readps;  // Variables it reads
        std::vector<AstVar*> writeps;  // Variables it writes
        explicit Block(AstNode* nodep_)
            : nodep{nodep_} {}
        bool isComb() const { return comb || bodyp; }
    };
    //! One reference that writes a variable
    struct Write final {
        std::size_t block;  // Index of the writing block
        VIntervalSet<uint64_t> bits;  // Bits it may write
        bool immediate;  // By a variable assignment, unless a delay applies
    };
    //! What a variable is connected to through combinational logic
    enum Mark : uint8_t {
        FROM_EVENT = 1,  // Driven by a statement that an event resumes
        FROM_TIME = 2,  // Driven from outside the design, or by a statement a delay resumes
        TO_TRIGGER = 4,  // Its events matter
        TO_SAMPLE = 8,  // Read by a statement that an event resumes
        TO_LATE_SAMPLE = 16  // Read by a statement that a signal driven on an event resumes
    };

    // STATE
    const Design& m_design;  // Records the level-sensitive processes
    std::vector<Block> m_blocks;  // Statements of the design
    std::unordered_map<AstVar*, std::vector<Write>> m_writes;  // Writes of each variable
    std::unordered_map<AstVar*, std::size_t> m_userBlock;  // The first block using a variable
    std::unordered_set<AstVar*> m_sharedps;  // Variables several blocks use
    std::unordered_set<AstVar*> m_initializedps;  // Variables with a declared initial value
    std::unordered_set<AstVar*> m_inputps;  // Input ports no instance in the design drives
    std::unordered_set<std::string> m_externalNames;  // Objects that external names denote
    std::vector<AstVar*> m_externalps;  // Variables with such a name
    V3Graph m_graph;  // Combinational connections of the variables
    std::unordered_map<AstVar*, V3GraphVertex*> m_vertexps;  // Vertex of each variable
    std::size_t m_converted = 0;  // Statistic

    // METHODS
    void addRef(AstVarRef* refp, bool write, bool immediate) {
        AstVar* const varp = refp->varp();
        const std::size_t index = m_blocks.size() - 1;
        if (m_userBlock.emplace(varp, index).first->second != index) m_sharedps.insert(varp);
        if (!write) {
            m_blocks.back().readps.push_back(varp);
            return;
        }
        m_blocks.back().writeps.push_back(varp);
        bool exact = false;
        m_writes[varp].push_back({index, refBits(refp, exact), immediate});
    }
    void addPin(AstPin* pinp) {
        AstVar* const portp = pinp->modVarp();
        if (!portp || !pinp->exprp()) return;
        const bool in = portp->isNonOutput();
        const bool out = portp->isWritable();
        m_blocks.emplace_back(pinp);
        Block& block = m_blocks.back();
        // Any statement may drive either side of an inout, at any time
        block.comb = !(in && out);
        block.event = block.timed = block.observer = in && out;
        if (in) {
            m_inputps.erase(portp);
            block.writeps.push_back(portp);
            const uint64_t width = std::max(portp->width(), 1);
            m_writes[portp].push_back({m_blocks.size() - 1, {0, width}, false});
        }
        if (out) block.readps.push_back(portp);
        pinp->exprp()->foreach([&](AstVarRef* refp) {
            if (in) addRef(refp, false, false);
            if (out) addRef(refp, true, false);
        });
    }
    void addDelay(Block& block, const AstDelay* delayp) const {
        const AstTimeImport* const timep = VN_CAST(delayp->lhsp(), TimeImport);
        const AstConst* const constp = timep ? VN_CAST(timep->lhsp(), Const) : nullptr;
        block.timed = true;
        if (!constp || constp->num().toDouble() <= 0) block.event = block.delta = true;
    }
    void addStmt(AstNode* nodep) {
        m_blocks.emplace_back(nodep);
        Block& block = m_blocks.back();
        const auto it = m_design.levelProcesses.find(nodep);
        if (it != m_design.levelProcesses.end()) block.initp = it->second;
        bool pure = true;
        bool immediate = false;  // Under a variable assignment
        nodep->foreach([&](AstNode* subp) {
            if (VN_IS(subp, NodeStmt)) immediate = VN_IS(subp, Assign);
            if (AstVarRef* const refp = VN_CAST(subp, VarRef)) {
                if (refp->access().isReadOrRW()) addRef(refp, false, false);
                if (refp->access().isWriteOrRW()) addRef(refp, true, immediate);
            } else if (AstSenItem* const itemp = VN_CAST(subp, SenItem)) {
                block.event = true;
                itemp->foreach([&](AstVarRef* refp) { block.triggerps.push_back(refp->varp()); });
            } else if (const AstDelay* const delayp = VN_CAST(subp, Delay)) {
                addDelay(block, delayp);
            } else if (subp->dtypep() && (VN_IS(subp, Dot) || VN_IS(subp, ParseRef))) {
                // Only an external name already has its type before linking
                const AstDot* const dotp = VN_CAST(subp, Dot);
                m_externalNames.insert((dotp ? dotp->rhsp() : subp)->name());
            } else if (!subp->isPure()) {
                pure = false;
            }
        });
        const AstAlways* const alwaysp = VN_CAST(nodep, Always);
        block.comb = alwaysp && !block.event && !block.timed;
        block.observer = block.comb && (!pure || alwaysp->keyword() == VAlwaysKwd::ALWAYS_LATCH);
        // A time-zero run is over before the first event
        if (!block.comb && !block.event && !VN_IS(nodep, InitialStatic)) block.timed = true;
    }
    void collect(AstNetlist* rootp) {
        std::unordered_set<const AstNode*> initps;
        for (const auto& entry : m_design.levelProcesses) initps.insert(entry.second);
        const auto isInitialValue = [](const AstNode* nodep) {
            return VN_IS(nodep, InitialStatic)
                   && !nodep->exists([](const AstAssignDly*) { return true; });
        };
        rootp->foreach([this](AstVar* varp) {
            if (varp->isNonOutput()) m_inputps.insert(varp);
        });
        for (AstNodeModule* const modp : rootp->modulespList()) {
            for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
                if (AstCell* const cellp = VN_CAST(nodep, Cell)) {
                    for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
                        addPin(pinp);
                    }
                } else if (VN_IS(nodep, Var) || initps.count(nodep)) {
                    continue;
                } else if (isInitialValue(nodep)) {
                    nodep->foreach(
                        [this](AstVarRef* refp) { m_initializedps.insert(refp->varp()); });
                } else {
                    addStmt(nodep);
                }
            }
        }
        if (m_externalNames.empty()) return;
        rootp->foreach([this](AstVar* varp) {
            if (m_externalNames.count(varp->name())) m_externalps.push_back(varp);
        });
    }

    //! Whether a variable never changes after time zero
    bool isConstant(AstVar* varp) const {
        if (m_inputps.count(varp)) return false;
        if (std::count(m_externalps.begin(), m_externalps.end(), varp)) return false;
        const auto it = m_writes.find(varp);
        return it == m_writes.end()
               || std::all_of(it->second.begin(), it->second.end(), [this](const Write& write) {
                      const Block& writer = m_blocks[write.block];
                      return writer.comb && writer.readps.empty();
                  });
    }
    //! Whether the process alone is a function of the signals it is sensitive to
    bool isCandidate(const Block& block) const {
        const CombBodyVisitor& body = *block.bodyp;
        if (!body.isFunction()) return false;
        for (AstVar* const varp : body.variableps()) {
            if (m_sharedps.count(varp)) return false;
        }
        VarBits listed;  // Bits whose events the sensitivity list names
        VN_AS(block.nodep, Always)->sentreep()->foreach([&](AstVarRef* refp) {
            bool exact = false;
            const VIntervalSet<uint64_t> bits = refBits(refp, exact);
            if (exact) listed[refp->varp()].add(bits);
        });
        for (const auto& entry : body.early()) {
            const auto it = m_writes.find(entry.first);
            // A shared variable has no events
            if (it != m_writes.end()
                && std::any_of(it->second.begin(), it->second.end(), [this](const Write& write) {
                       return write.immediate && !m_blocks[write.block].comb;
                   })) {
                return false;
            }
            if (!entry.second.minus(listed[entry.first]).empty() && !isConstant(entry.first)) {
                return false;
            }
        }
        return true;
    }

    V3GraphVertex* vertexp(AstVar* varp) {
        V3GraphVertex*& vtxp = m_vertexps[varp];
        if (!vtxp) vtxp = new V3GraphVertex{&m_graph};
        return vtxp;
    }
    //! Mark the variables, and all they connect to in the given direction
    template <GraphWay::en N_Way>
    void mark(const std::vector<AstVar*>& varps, Mark bit) {
        std::vector<V3GraphVertex*> todo;
        const auto visit = [&](V3GraphVertex* vtxp) {
            if (vtxp->user() & bit) return;
            vtxp->user(vtxp->user() | bit);
            todo.push_back(vtxp);
        };
        for (AstVar* const varp : varps) visit(vertexp(varp));
        while (!todo.empty()) {
            V3GraphVertex* const vtxp = todo.back();
            todo.pop_back();
            for (V3GraphEdge& edge : vtxp->edges<N_Way>()) visit(edge.furtherp<N_Way>());
        }
    }
    void makeGraph() {
        m_graph.clear();
        m_vertexps.clear();
        for (const Block& block : m_blocks) {
            if (!block.isComb()) continue;
            V3GraphVertex* const blockVtxp = new V3GraphVertex{&m_graph};
            for (AstVar* const varp : block.readps) {
                new V3GraphEdge{&m_graph, vertexp(varp), blockVtxp, 1};
            }
            for (AstVar* const varp : block.writeps) {
                new V3GraphEdge{&m_graph, blockVtxp, vertexp(varp), 1};
            }
        }
        m_graph.stronglyConnected(&V3GraphEdge::followAlwaysTrue);  // Colors the loops
        for (V3GraphVertex& vtx : m_graph.vertices()) vtx.user(0);
    }
    //! What the block reads when this signal resumes it: an asynchronous reset selects the
    //! reset values, so what the clocked branch reads is not sampled on it
    static std::vector<AstVar*> sampledOn(const Block& block, const AstVar* triggerp) {
        const AstAlways* const alwaysp = VN_CAST(block.nodep, Always);
        AstIf* const ifp = alwaysp ? VN_CAST(alwaysp->stmtsp(), If) : nullptr;
        if (!ifp || ifp->nextp() || !ifp->condp()->forall([&](const AstVarRef* refp) {
                return refp->varp() == triggerp;
            })
            || alwaysp->sentreep()->exists([&](const AstSenItem* itemp) {
                   return itemp->edgeType() == VEdgeType::ET_CHANGED;
               })) {
            return block.readps;
        }
        std::vector<AstVar*> varps;
        for (AstNode* stmtp = ifp->thensp(); stmtp; stmtp = stmtp->nextp()) {
            stmtp->foreach([&](AstVarRef* refp) { varps.push_back(refp->varp()); });
        }
        return varps;
    }
    void markGraph() {
        if (!v3Global.opt.vhdlCombInputs()) {
            mark<GraphWay::FORWARD>({m_inputps.begin(), m_inputps.end()}, FROM_TIME);
        }
        for (const Block& block : m_blocks) {
            if (block.isComb()) continue;
            if (block.event) mark<GraphWay::FORWARD>(block.writeps, FROM_EVENT);
            if (block.timed) mark<GraphWay::FORWARD>(block.writeps, FROM_TIME);
        }
        mark<GraphWay::REVERSE>(m_externalps, TO_TRIGGER);
        for (const Block& block : m_blocks) {
            if (block.observer) mark<GraphWay::REVERSE>(block.readps, TO_TRIGGER);
            if (block.isComb() || !block.event) continue;
            mark<GraphWay::REVERSE>(block.triggerps, TO_TRIGGER);
            mark<GraphWay::REVERSE>(block.readps, TO_SAMPLE);
            if (block.delta) mark<GraphWay::REVERSE>(block.readps, TO_LATE_SAMPLE);
            for (AstVar* const varp : block.triggerps) {
                if (!(vertexp(varp)->user() & FROM_EVENT)) continue;
                mark<GraphWay::REVERSE>(sampledOn(block, varp), TO_LATE_SAMPLE);
            }
        }
    }
    //! Whether the design can tell the process from a combinational block
    bool isObservable(std::size_t index) {
        for (const auto& entry : m_blocks[index].bodyp->written()) {
            if (!m_blocks[index].bodyp->signalps().count(entry.first)) continue;
            const V3GraphVertex* const vtxp = vertexp(entry.first);
            const uint32_t marks = vtxp->user();
            if (vtxp->color()) return true;  // Loops settle by deltas
            if (v3Global.opt.vhdlSynthTiming()) {
                // Hardware has no delta cycles, so a clock passes through with no delay
                if ((marks & (TO_TRIGGER | TO_SAMPLE | FROM_TIME)) == (TO_SAMPLE | FROM_TIME)) {
                    return true;
                }
            } else {
                if (marks & (TO_TRIGGER | TO_LATE_SAMPLE)) return true;
                if ((marks & TO_SAMPLE) && (marks & FROM_TIME)) return true;
            }
            // Another driver of the same bits, or one that a clock updates
            for (const Write& write : m_writes[entry.first]) {
                if (write.block == index) continue;
                if (!m_blocks[write.block].isComb()) return true;
                if (!(write.bits.minus(entry.second) == write.bits)) return true;
            }
        }
        return false;
    }
    bool dropObservable() {
        makeGraph();
        markGraph();
        std::vector<Block*> dropps;
        for (std::size_t i = 0; i < m_blocks.size(); ++i) {
            if (m_blocks[i].bodyp && isObservable(i)) dropps.push_back(&m_blocks[i]);
        }
        for (Block* const blockp : dropps) blockp->bodyp.reset();
        return !dropps.empty();
    }

    void convert(const Block& block) {
        ++m_converted;
        AstAlways* const alwaysp = VN_AS(block.nodep, Always);
        std::vector<AstAssignDly*> assignps;
        alwaysp->foreach([&](AstAssignDly* assignp) { assignps.push_back(assignp); });
        for (AstAssignDly* const assignp : assignps) {
            assignp->replaceWith(new AstAssign{assignp->fileline(),
                                               assignp->lhsp()->unlinkFrBack(),
                                               assignp->rhsp()->unlinkFrBack()});
            assignp->deleteTree();
        }
        alwaysp->keyword(VAlwaysKwd::ALWAYS_STAR);
        alwaysp->sentreep()->unlinkFrBack()->deleteTree();
        // The block settles at time zero, so its time-zero run goes, with its temporaries
        std::set<AstVar*> tempps;
        block.initp->foreach([&](AstVarRef* refp) {
            if (!m_userBlock.count(refp->varp()) && !m_initializedps.count(refp->varp())) {
                tempps.insert(refp->varp());
            }
        });
        block.initp->unlinkFrBack()->deleteTree();
        for (AstVar* const varp : tempps) varp->unlinkFrBack()->deleteTree();
    }

public:
    // CONSTRUCTORS
    CombProcesses(AstNetlist* rootp, const Design& design)
        : m_design{design} {
        collect(rootp);
        for (Block& block : m_blocks) {
            if (!block.initp) continue;
            block.bodyp.reset(new CombBodyVisitor{VN_AS(block.nodep, Always)->stmtsp()});
            if (!isCandidate(block)) block.bodyp.reset();
        }
        while (dropObservable()) {}
        for (const Block& block : m_blocks) {
            if (block.bodyp) convert(block);
        }
        V3Stats::addStat("VHDL, processes made combinational", m_converted);
    }
    ~CombProcesses() = default;
};

}  // namespace

bool isRepeatable(AstNodeStmt* bodyp) {
    const CombBodyVisitor body{bodyp, true};
    return body.isPure() && !body.storagep();
}

void auditTiming(AstNetlist* rootp, const Design& design,
                 const std::vector<AstNodeModule*>& topps) {
    TimingAudit{rootp, design, topps};
}

void makeCombProcesses(AstNetlist* rootp, const Design& design) {
    if (!design.levelProcesses.empty()) CombProcesses{rootp, design};
}

}  // namespace vhdlnative
