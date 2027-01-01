// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend lowering: checks at run time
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
// The checks of --runtime-check-index and --runtime-check-resize. Where the lowering meets an
// index or a resize, it adds a statement before the one being lowered, which sets a flag and
// stores the values. So it runs where VHDL evaluates the expression. It has copies of all that it
// reads: the expressions of the design stay as they are without the checks.
//
// Once a process is complete, a mark takes the place of each check, which is a comment, and the
// check is kept outside of the tree until the end of the frontend. So the checks change nothing
// about how the frontend takes a process, or what the timing audit sees.
//
// At the end of a time step, a block of the module reports the flags. Where a process may run
// again in the same time step because its inputs had not settled, each run clears the flag first.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Options.h"
#include "V3VhdlNativeLowerImpl.h"

namespace vhdlnative {

static const char* const CHECK_MARK = "VHDL run-time check ";

//! For the statements of a check. Coverage and warnings are about the design: an '=' at an edge, a
//! signal that is read there or a comparison that is always false mean nothing in a check.
static FileLine* quietFileline(FileLine* flp) {
    FileLine* const newp = new FileLine{flp};
    newp->coverageOn(false);
    newp->modifyWarnOff(V3ErrorCode::I_LINT, true);
    return newp;
}

//! Call f(check, mark) for the marks in these statements
static void foreachCheck(Design& design, AstNode* nodesp,
                         const std::function<void(RunCheck&, AstComment*)>& f) {
    if (design.runChecks.empty() || !nodesp) return;
    std::vector<AstComment*> markps;
    nodesp->foreachAndNext([&](AstComment* markp) {
        if (VString::startsWith(markp->name(), CHECK_MARK)) markps.push_back(markp);
    });
    for (AstComment* const markp : markps) {
        f(design.runChecks.at(std::stoul(markp->name().substr(std::strlen(CHECK_MARK)))), markp);
    }
}

//######################################################################
// Lowering

//! A name in the format of a message
static std::string quoted(const std::string& name) {
    return VString::replaceSubstr(name, "%", "%%");
}

//! Add a generate statement or a block to what a message says about the place. The instance only
//! has the module, which may have many copies of one statement.
void Lowering::enterCheckPlace(const std::string& label) {
    if (label.empty()) return;
    if (!m_checkPlace.empty()) m_checkPlace += ".";
    m_checkPlace += quoted(label);
}

//! Whether a check can be made here. What elaboration evaluates is no matter of the run time.
bool Lowering::canCheck() const {
    return m_modp && !VN_IS(m_modp, Package) && m_materializeLocals && !m_evaluating;
}
bool Lowering::checksIndex() const { return v3Global.opt.runtimeCheckIndex() && canCheck(); }

//! The variable that a check sets: the flag of a place, or that of a guard, see guardLater. Null
//! for any other statement.
static const AstVar* setBy(const Design& design, const AstNode* nodep) {
    const AstIf* const ifp = VN_CAST(nodep, If);
    const AstAssign* const assignp = ifp ? VN_CAST(ifp->thensp(), Assign) : nullptr;
    const AstVarRef* const refp = assignp ? VN_CAST(assignp->lhsp(), VarRef) : nullptr;
    if (!refp) return nullptr;
    const AstVar* const varp = refp->varp();
    return design.runCheckFlags.count(varp) || design.runCheckOperandps.count(varp) ? varp
                                                                                    : nullptr;
}
//! The checks in these statements
static std::vector<AstIf*> checksIn(const Design& design, AstNode* nodesp) {
    std::vector<AstIf*> checkps;
    if (design.runCheckFlags.empty() || !nodesp) return checkps;
    nodesp->foreachAndNext([&](AstIf* ifp) {
        if (setBy(design, ifp)) checkps.push_back(ifp);
    });
    return checkps;
}
//! The first of these statements that is no check
const AstNode* Lowering::afterChecks(const AstNode* nodesp) const {
    while (nodesp && setBy(*m_designp, nodesp)) nodesp = nodesp->nextp();
    return nodesp;
}
//! Whether statements do nothing but check
bool Lowering::onlyChecks(const AstNode* nodesp) const { return !afterChecks(nodesp); }
bool Lowering::hasChecks(AstNode* nodesp) const { return !checksIn(*m_designp, nodesp).empty(); }
//! The references in the checks of these statements, each with its check
std::unordered_map<const AstNode*, AstIf*> Lowering::refsOfChecks(AstNode* nodesp) const {
    std::unordered_map<const AstNode*, AstIf*> refps;
    for (AstIf* const ifp : checksIn(*m_designp, nodesp)) {
        ifp->foreach([&](const AstVarRef* refp) { refps.emplace(refp, ifp); });
    }
    return refps;
}

//! Lower an expression that only a check needs. Null, and no check, if that fails or if it needs
//! statements of its own: these would be seen as a part of the design.
AstNodeExpr* Lowering::lowerForCheck(const Expr& expr, const VType* contextp) {
    AstNodeStmt* const outerPendingp = takePendingStmts();
    AstNodeExpr* valuep = nullptr;
    {
        const Trying trying{*this};
        VL_RESTORER(m_forCheck);
        m_forCheck = true;
        valuep = lowerExpr(expr, contextp);
        if (valuep && trying.failed()) VL_DO_CLEAR(valuep->deleteTree(), valuep = nullptr);
    }
    AstNodeStmt* const pendingp = takePendingStmts();
    m_pendingStmtp = outerPendingp;
    if (!pendingp) return valuep;
    if (valuep && onlyChecks(pendingp)) {
        addPendingStmt(pendingp);
        return valuep;
    }
    pendingp->deleteTree();
    if (valuep) valuep->deleteTree();
    return nullptr;
}

static AstNodeExpr* newTest(AstNodeExpr* exprp) {
    exprp->dtypep(exprp->findBitDType());
    return exprp;
}

//! A variable that only checks use. It gets into a module with them.
static AstVar* newCheckOperand(Design& design, FileLine* flp, AstNodeDType* dtp) {
    AstVar* const varp = new AstVar{
        flp, VVarType::VAR, "__Vcheckop_" + std::to_string(design.runCheckOperandps.size()), dtp};
    design.runCheckOperandps[varp].reset(varp);
    return varp;
}

//! A large value that an expression for a check reads several times, as for forManyReads. There is
//! no statement for it: each check with the variable computes it for itself, see computeHeld.
AstNodeExpr* Lowering::holdForCheck(AstNodeExpr* valuep) {
    FileLine* const flp = valuep->fileline();
    AstVar* const varp = new AstVar{flp, VVarType::VAR, "__Vcheckheld", valuep->dtypep()};
    CheckValue& held = m_checkValues[varp];
    held.varp.reset(varp);
    held.valuep.reset(valuep);
    return new AstVarRef{flp, varp, VAccess::READ};
}
//! The statements that compute what holdForCheck keeps for these nodes of one check, which then
//! read a variable of that check. `varps` has those variables.
AstNodeStmt* Lowering::computeHeld(AstNode* nodesp,
                                   std::unordered_map<const AstVar*, AstVar*>& varps) const {
    AstNodeStmt* stmtsp = nullptr;
    if (m_checkValues.empty() || !nodesp) return stmtsp;
    nodesp->foreachAndNext([&](AstVarRef* refp) {
        const auto it = m_checkValues.find(refp->varp());
        if (it == m_checkValues.end()) return;
        AstVar*& varp = varps[refp->varp()];
        if (!varp) {
            AstNodeExpr* const valuep = it->second.valuep->cloneTree(false);
            FileLine* const flp = valuep->fileline();
            varp = newCheckOperand(*m_designp, flp, valuep->dtypep());
            AstAssign* const assignp
                = new AstAssign{flp, new AstVarRef{flp, varp, VAccess::WRITE}, valuep};
            // What the value itself reads comes first
            stmtsp = AstNode::addNextNull(stmtsp, computeHeld(assignp, varps));
            stmtsp = AstNode::addNextNull<AstNodeStmt, AstNodeStmt>(stmtsp, assignp);
        }
        refp->varp(varp);
    });
    return stmtsp;
}

//! Leave the reports of errors, such as a division by zero, out of a check: the design has them.
//! In this frontend an expression with statements always is a value and such a report.
static void dropReports(AstIf* ifp) {
    std::vector<AstExprStmt*> exprps;
    ifp->foreach([&](AstExprStmt* exprp) { exprps.push_back(exprp); });
    // The inner ones first, as a report can have others in its condition
    for (auto it = exprps.rbegin(); it != exprps.rend(); ++it) {
        AstExprStmt* const exprp = *it;
        exprp->replaceWith(exprp->resultp()->unlinkFrBack());
        exprp->deleteTree();
    }
}

static void guardCheck(AstIf* ifp, const AstNodeExpr* condp, bool holds) {
    FileLine* const flp = ifp->fileline();
    AstNodeExpr* guardp = const_cast<AstNodeExpr*>(condp)->cloneTree(false);
    if (!holds) guardp = newTest(new AstLogNot{flp, guardp});
    AstNodeExpr* const badp = ifp->condp()->unlinkFrBack();
    ifp->condp(newTest(new AstLogAnd{flp, guardp, badp}));
    dropReports(ifp);
}
//! Let the checks in these statements only count where a condition holds, or where it does not.
//! True if there are any.
bool Lowering::guardChecks(AstNode* nodesp, const AstNodeExpr* condp, bool holds) const {
    const std::vector<AstIf*> checkps = checksIn(*m_designp, nodesp);
    for (AstIf* const ifp : checkps) guardCheck(ifp, condp, holds);
    return !checkps.empty();
}

//! A guard for the checks in `laterp`, which only count where a condition does not hold. It is a
//! check itself, that a variable holds the result of: the other checks only read that.
AstNodeStmt* Lowering::guardLater(const AstNodeExpr* condp, AstNode* laterp) {
    FileLine* const flp = condp->fileline();
    AstVar* const varp = newCheckOperand(*m_designp, flp, condp->findBitDType());
    AstNodeExpr* const refp = new AstVarRef{flp, varp, VAccess::READ};
    guardChecks(laterp, refp, true);
    refp->deleteTree();
    AstIf* const ifp = new AstIf{
        flp, newTest(new AstLogNot{flp, const_cast<AstNodeExpr*>(condp)->cloneTree(false)}),
        new AstAssign{flp, new AstVarRef{flp, varp, VAccess::WRITE},
                      new AstConst{flp, AstConst::BitTrue{}}}};
    dropReports(ifp);
    return ifp;
}
//! Add the checks that depend on a guard among these. A guard is before them.
void Lowering::addDependentChecks(AstNode* nodesp, std::unordered_set<AstIf*>& checkps) const {
    if (checkps.empty()) return;
    std::unordered_set<const AstVar*> guardps;
    for (AstIf* const ifp : checksIn(*m_designp, nodesp)) {
        if (ifp->exists([&](const AstVarRef* refp) { return guardps.count(refp->varp()) != 0; })) {
            checkps.insert(ifp);
        }
        const AstVar* const varp = setBy(*m_designp, ifp);
        if (checkps.count(ifp) && m_designp->runCheckOperandps.count(varp)) guardps.insert(varp);
    }
}

//! A value that a check reads, as often as it likes: a check computes its operands for itself, in
//! statements that are a part of it. So nothing but the check tells that it is there.
AstNodeExpr* Lowering::CheckOperands::hold(const AstNodeExpr* exprp) {
    AstNodeExpr* const valuep = const_cast<AstNodeExpr*>(exprp)->cloneTree(false);
    if (VN_IS(valuep, Const)) return valuep;
    FileLine* const flp = exprp->fileline();
    AstVar* const varp = newCheckOperand(m_design, flp, exprp->dtypep());
    m_stmtsp = AstNode::addNextNull<AstNodeStmt, AstNodeStmt>(
        m_stmtsp, new AstAssign{flp, new AstVarRef{flp, varp, VAccess::WRITE}, valuep});
    return new AstVarRef{flp, varp, VAccess::READ};
}
CheckBounds Lowering::CheckOperands::hold(const CheckBounds& bounds) {
    AstNodeExpr* const leftp = hold(bounds.leftp.get());
    return CheckBounds{leftp, hold(bounds.rightp.get()), bounds.ascending};
}

//! Check something before the statement being lowered. `text` has a place for each of `valueps`,
//! and `what` is for the number of times. All of it reads the operands.
void Lowering::addCheck(FileLine* flp, const std::string& text, const std::string& what,
                        AstNodeExpr* badp, const std::vector<AstNodeExpr*>& valueps,
                        const CheckOperands& operands) {
    std::vector<RunCheckSite>& sites = m_designp->runCheckSites;
    std::string place = m_checkPlace.empty() ? "" : m_checkPlace + ": ";
    if (!m_inlineFrames.empty()) {
        // A call within a call belongs to the outer one, as a recursion can be deep
        const InlineFrame& frame = m_inlineFrames.front();
        place += "in " + quoted(frame.declp->spelling) + " called at "
                 + quoted(frame.callp->filebasename()) + ":"
                 + std::to_string(frame.callp->firstLineno()) + ": ";
    }
    std::string key = flp->ascii() + ":" + std::to_string(flp->firstColumn()) + ":" + place + text;
    if (!m_inlineFrames.empty()) {
        key += ":" + std::to_string(m_inlineFrames.front().callp->firstColumn());
    }
    const auto pair = m_checkSites.emplace(key, sites.size());
    if (pair.second) {
        const std::string name = "__Vcheck_" + std::to_string(sites.size());
        RunCheckSite site;
        FileLine* const quietFlp = quietFileline(flp);
        site.flp = quietFlp;
        site.key = key;
        site.text = place + text;
        site.what = place + what;
        site.flagp.reset(
            new AstVar{quietFlp, VVarType::VAR, name, findBasic(flp, VBasicDTypeKwd::LOGIC)});
        for (const AstNodeExpr* const valuep : valueps) {
            site.valueps.emplace_back(new AstVar{
                quietFlp, VVarType::VAR, name + "__value" + std::to_string(site.valueps.size()),
                valuep->dtypep()});
        }
        m_designp->runCheckFlags.emplace(site.flagp.get(), sites.size());
        sites.push_back(std::move(site));
    }
    const RunCheckSite& site = sites[pair.first->second];
    AstNodeStmt* stmtsp = new AstAssign{flp, new AstVarRef{flp, site.flagp.get(), VAccess::WRITE},
                                        new AstConst{flp, AstConst::BitTrue{}}};
    for (std::size_t i = 0; i < valueps.size(); ++i) {
        stmtsp->addNext(new AstAssign{
            flp, new AstVarRef{flp, site.valueps[i].get(), VAccess::WRITE}, valueps[i]});
    }
    AstIf* const ifp = new AstIf{flp, badp, stmtsp};
    for (const CheckGuard* guardp = m_checkGuardp; guardp; guardp = guardp->m_outerp) {
        guardCheck(ifp, guardp->m_condp, guardp->m_holds);
    }
    std::unordered_map<const AstVar*, AstVar*> heldps;
    if (AstNodeStmt* const heldp = computeHeld(ifp, heldps)) ifp->addThensp(heldp);
    if (AstNodeStmt* const heldp = computeHeld(operands.m_stmtsp, heldps)) ifp->addThensp(heldp);
    if (operands.m_stmtsp) ifp->addThensp(operands.m_stmtsp);
    dropReports(ifp);
    addPendingStmt(ifp);
}

//! Put marks in the place of the checks in a process, whose statements are complete. `stmtsp` is
//! the first one.
void Lowering::markChecks(AstNodeStmt*& stmtsp) {
    for (AstIf* const ifp : checksIn(*m_designp, stmtsp)) {
        const auto flagIt = m_designp->runCheckFlags.find(setBy(*m_designp, ifp));
        const std::size_t site
            = flagIt == m_designp->runCheckFlags.end() ? RunCheck::GUARD : flagIt->second;
        AstComment* const markp = new AstComment{
            ifp->fileline(), CHECK_MARK + std::to_string(m_designp->runChecks.size())};
        if (ifp == stmtsp) {
            stmtsp = markp;
            if (AstNode* const restp = ifp->nextp()) {
                stmtsp->addNext(VN_AS(restp->unlinkFrBackWithNext(), NodeStmt));
            }
        } else {
            ifp->replaceWith(markp);
        }
        m_designp->runChecks.push_back(
            RunCheck{site, std::unique_ptr<AstIf, NodeDeleter>{ifp}, false});
    }
}

CheckBounds Lowering::boundsOf(FileLine* flp, const VType& type) const {
    return CheckBounds{makeIndex(flp, type.left()), makeIndex(flp, type.right()), type.ascending};
}

//! The largest value of an index, which then is never negative; -1 if it may have any value
static int64_t largestIndex(const AstNodeExpr* indexp) {
    const AstExtend* const extendp = VN_CAST(indexp, Extend);
    const int width = extendp ? extendp->lhsp()->width() : 32;
    return width < 31 ? (int64_t{1} << width) - 1 : -1;
}
//! Whether the values from `low` to `high` are all in the bounds
static bool alwaysIn(const CheckBounds& bounds, int64_t low, int64_t high) {
    const AstConst* const leftp = VN_CAST(bounds.leftp.get(), Const);
    const AstConst* const rightp = VN_CAST(bounds.rightp.get(), Const);
    if (!leftp || !rightp) return false;
    const AstConst* const lowp = bounds.ascending ? leftp : rightp;
    const AstConst* const highp = bounds.ascending ? rightp : leftp;
    return lowp->toSInt() <= low && high <= highp->toSInt();
}
static AstNodeExpr* newOutside(const AstNodeExpr* valuep, const CheckBounds& bounds) {
    FileLine* const flp = valuep->fileline();
    const auto copy = [](const AstNodeExpr* exprp) {
        return const_cast<AstNodeExpr*>(exprp)->cloneTree(false);
    };
    const AstNodeExpr* const lowp = (bounds.ascending ? bounds.leftp : bounds.rightp).get();
    const AstNodeExpr* const highp = (bounds.ascending ? bounds.rightp : bounds.leftp).get();
    return newTest(new AstLogOr{flp, newTest(new AstLtS{flp, copy(valuep), copy(lowp)}),
                                newTest(new AstGtS{flp, copy(valuep), copy(highp)})});
}
//! The text of a bound. One that is only known at run time is one of the values.
static std::string boundText(const AstNodeExpr* boundp, std::vector<AstNodeExpr*>& valueps) {
    if (const AstConst* const constp = VN_CAST(boundp, Const)) {
        return std::to_string(constp->toSInt());
    }
    valueps.push_back(const_cast<AstNodeExpr*>(boundp)->cloneTree(false));
    return "%0d";
}
static std::string rangeText(const CheckBounds& range, std::vector<AstNodeExpr*>& valueps) {
    const std::string left = boundText(range.leftp.get(), valueps);
    return left + (range.ascending ? " to " : " downto ") + boundText(range.rightp.get(), valueps);
}
//! Text for the final message, which has no values
static std::string fixedText(const CheckBounds& range) {
    if (!VN_IS(range.leftp.get(), Const) || !VN_IS(range.rightp.get(), Const)) return "";
    std::vector<AstNodeExpr*> valueps;  // Stays empty
    return " " + rangeText(range, valueps);
}

//! Check an index of a value of `type`, or of a slice of that with the bounds `withinp`
void Lowering::checkIndex(FileLine* flp, const AstNodeExpr* indexp, const VType& type,
                          const CheckBounds* withinp) {
    const CheckBounds own = boundsOf(flp, type);
    const int64_t largest = largestIndex(indexp);
    if (largest >= 0 && alwaysIn(withinp ? *withinp : own, 0, largest)) return;
    if (const AstConst* const constp = VN_CAST(indexp, Const)) {
        if (alwaysIn(withinp ? *withinp : own, constp->toSInt(), constp->toSInt())) return;
    }
    CheckOperands operands{*m_designp};
    std::vector<AstNodeExpr*> valueps{operands.hold(indexp)};
    const CheckBounds bounds = operands.hold(withinp ? *withinp : own);
    AstNodeExpr* const badp = newOutside(valueps[0], bounds);
    const std::string range = rangeText(bounds, valueps);
    addCheck(flp, "Index %0d is out of range " + range, "Index out of range" + fixedText(bounds),
             badp, valueps, operands);
}
//! Check a slice. The bounds of a null slice need not be in the array (IEEE 1076-2008 8.5).
void Lowering::checkSlice(FileLine* flp, const CheckBounds& given, const VType& type,
                          const CheckBounds* withinp) {
    const CheckBounds own = boundsOf(flp, type);
    const AstConst* const leftp = VN_CAST(given.leftp.get(), Const);
    const AstConst* const rightp = VN_CAST(given.rightp.get(), Const);
    if (leftp && rightp) {
        const int64_t low = (given.ascending ? leftp : rightp)->toSInt();
        const int64_t high = (given.ascending ? rightp : leftp)->toSInt();
        if (low > high || alwaysIn(withinp ? *withinp : own, low, high)) return;
    }
    CheckOperands operands{*m_designp};
    const CheckBounds slice = operands.hold(given);
    const CheckBounds bounds = operands.hold(withinp ? *withinp : own);
    const auto copy = [](const std::unique_ptr<AstNodeExpr, NodeDeleter>& exprp) {
        return exprp->cloneTree(false);
    };
    AstNodeExpr* const anyp
        = newTest(new AstLteS{flp, copy(slice.ascending ? slice.leftp : slice.rightp),
                              copy(slice.ascending ? slice.rightp : slice.leftp)});
    AstNodeExpr* const outsidep = newTest(new AstLogOr{flp, newOutside(slice.leftp.get(), bounds),
                                                       newOutside(slice.rightp.get(), bounds)});
    std::vector<AstNodeExpr*> valueps;
    const std::string text = rangeText(slice, valueps);
    const std::string range = rangeText(bounds, valueps);
    addCheck(flp, "Slice " + text + " is out of range " + range,
             "Slice out of range" + fixedText(bounds), newTest(new AstLogAnd{flp, anyp, outsidep}),
             valueps, operands);
}
//! Check a slice of `length` elements at a right bound
void Lowering::checkSliceAt(FileLine* flp, const AstNodeExpr* rightp, int64_t length,
                            bool ascending, const VType& type, const CheckBounds* withinp) {
    const CheckBounds own = boundsOf(flp, type);
    const CheckBounds& bounds = withinp ? *withinp : own;
    const int64_t largest = largestIndex(rightp);
    const int64_t distance = length - 1;
    if (length <= 0
        || (largest >= 0
            && alwaysIn(bounds, ascending ? -distance : 0,
                        ascending ? largest : largest + distance))) {
        return;
    }
    const auto right = [&]() { return const_cast<AstNodeExpr*>(rightp)->cloneTree(false); };
    AstNodeExpr* leftp = right();
    if (distance) {
        AstNodeExpr* const distancep = makeIntConst(flp, distance);
        leftp = ascending ? static_cast<AstNodeExpr*>(new AstSub{flp, leftp, distancep})
                          : new AstAdd{flp, leftp, distancep};
        leftp->dtypep(findBasic(flp, VBasicDTypeKwd::INT));
    }
    checkSlice(flp, CheckBounds{leftp, right(), ascending}, type, withinp);
}

//! Check the slices that indexedPrefix looked through, from the inner one to `outer`, and set
//! `bounds` to those of `outer`. They start as those of the prefix. False if they are not known.
bool Lowering::checkSkipped(const Expr& outer, const Expr& prefix, const VType& type,
                            CheckBounds& bounds) {
    if (&outer == &prefix) return true;
    if (!checkSkipped(*outer.a, prefix, type, bounds) || hasToRun(*outer.b)
        || hasToRun(*outer.c)) {
        return false;
    }
    const VType index = intType(outer.flp);
    AstNodeExpr* const leftp = lowerForCheck(*outer.b, &index);
    AstNodeExpr* const rightp = lowerForCheck(*outer.c, &index);
    CheckBounds slice{leftp, rightp, outer.text != "downto"};
    if (!leftp || !rightp || !typeOfDType(leftp->dtypep()).isInt()
        || !typeOfDType(rightp->dtypep()).isInt()) {
        return false;
    }
    checkSlice(outer.flp, slice, type, &bounds);
    bounds = std::move(slice);
    return true;
}

//! Check that a signed number keeps its value with fewer bits
void Lowering::checkResize(FileLine* flp, const AstNodeExpr* valuep, const VType& target) {
    if (!v3Global.opt.runtimeCheckResize() || !canCheck()) return;
    if (AstConst* const constp = foldStatic(const_cast<AstNodeExpr*>(valuep))) {
        constp->deleteTree();
        return;
    }
    CheckOperands operands{*m_designp};
    AstNodeExpr* const numberp = operands.hold(valuep);
    // The result has the sign, so it is the same number if the bits left out are equal to that
    const int low = target.width - 1;
    const auto top
        = [&]() { return new AstSel{flp, numberp->cloneTree(false), low, valuep->width() - low}; };
    AstNodeExpr* const mixedp
        = newTest(new AstLogAnd{flp, newTest(new AstRedOr{flp, top()}),
                                newTest(new AstLogNot{flp, newTest(new AstRedAnd{flp, top()})})});
    const std::string bits = std::to_string(target.width) + " bits";
    addCheck(flp, "Resize of %0d to " + bits + " gives %0d",
             "Resize to " + bits + " changed the value", mixedp,
             {numberp, signedNarrow(flp, numberp->cloneTree(false), target)}, operands);
}

//! Replace a test of an event in the checks of these statements too
void Lowering::resolveChecks(const EventTest& test, AstNode* nodesp, const AstNodeExpr* eventp,
                             const AstNodeExpr* levelp) {
    foreachCheck(*m_designp, nodesp, [&](RunCheck& check, AstComment*) {
        std::vector<AstVarRef*> refps;
        check.stmtp->foreach([&](AstVarRef* refp) {
            if (refp->varp() == test.eventp || refp->varp() == test.levelp) refps.push_back(refp);
        });
        for (AstVarRef* const refp : refps) {
            const AstNodeExpr* const valuep = refp->varp() == test.eventp ? eventp : levelp;
            refp->replaceWith(const_cast<AstNodeExpr*>(valuep)->cloneTree(false));
            VL_DO_DANGLING(refp->deleteTree(), refp);
        }
    });
}

//! Checks in statements that may run again in the same time step, if `mayRerun` tells so
void Lowering::settleChecks(AstNode* nodesp, const std::function<bool(const AstNode*)>& mayRerun) {
    foreachCheck(*m_designp, nodesp, [&](RunCheck& check, AstComment* markp) {
        if (!mayRerun || mayRerun(markp)) check.holds = true;
    });
}

//######################################################################
// Put the checks into the tree

class RunChecks final {
    // TYPES
    //! The flags of one place, which each process that has the place sets for itself
    struct Place final {
        std::vector<RunCheckSite*> siteps;
    };

    // STATE
    Design& m_design;  // What the lowering found
    AstNodeModule* const m_modp;  // The module
    std::map<std::string, Place> m_places;  // By the key of the site
    std::vector<std::string> m_order;  // Those keys, in the order of the processes

    // METHODS
    static AstVarRef* read(const RunCheckSite& site, AstVar* varp) {
        return new AstVarRef{site.flp, varp, VAccess::READ};
    }
    static AstNodeStmt* clear(const RunCheckSite& site) {
        return new AstAssign{site.flp, new AstVarRef{site.flp, site.flagp.get(), VAccess::WRITE},
                             new AstConst{site.flp, AstConst::BitFalse{}}};
    }
    //! Put a variable that only checks use into the module
    void addVar(AstVar* varp, FileLine* flp) {
        auto& ownerp = m_design.runCheckOperandps.at(varp);
        if (ownerp) m_modp->addStmtsp(ownerp.release());
        varp->fileline(flp);
    }
    //! A variable that holds whether the checks after it count, in the place of a mark
    AstVar* addGuard(AstIf* ifp, AstComment* markp) {
        FileLine* const flp = quietFileline(ifp->fileline());
        AstAssign* const assignp = VN_AS(ifp->thensp(), Assign)->cloneTree(false);
        AstVar* const varp = VN_AS(assignp->lhsp(), VarRef)->varp();
        assignp->rhsp()->unlinkFrBack()->deleteTree();
        assignp->rhsp(ifp->condp()->cloneTree(false));
        assignp->foreach([&](AstNode* nodep) { nodep->fileline(flp); });
        addVar(varp, flp);
        markp->replaceWith(assignp);
        VL_DO_DANGLING(markp->deleteTree(), markp);
        return varp;
    }
    //! Let a check in the tree store its values with conditional expressions, not in a branch.
    //! V3Life forgets the constant value of a variable that a branch reads, such as an index in an
    //! unrolled loop, and V3Dfg needs that.
    void keepValues(AstIf* ifp, std::vector<AstVar*>& largeps) {
        if (ifp->thensp()->nextp() && ifp->condp()->nodeCount() > MAX_LOCAL_VALUE_NODES) {
            FileLine* const flp = ifp->fileline();
            AstNodeExpr* const condp = ifp->condp()->unlinkFrBack();
            AstVar* const varp = newCheckOperand(m_design, flp, condp->dtypep());
            ifp->addHereThisAsNext(
                new AstAssign{flp, new AstVarRef{flp, varp, VAccess::WRITE}, condp});
            ifp->condp(new AstVarRef{flp, varp, VAccess::READ});
            addVar(varp, flp);
            largeps.push_back(varp);
        }
        while (AstNode* const nextp = ifp->thensp()->nextp()) {
            AstAssign* const assignp = VN_AS(nextp->unlinkFrBack(), Assign);
            AstVar* const varp = VN_AS(assignp->lhsp(), VarRef)->varp();
            FileLine* const flp = assignp->fileline();
            AstNodeExpr* const valuep = assignp->rhsp()->unlinkFrBack();
            assignp->rhsp(new AstCond{flp, ifp->condp()->cloneTree(false), valuep,
                                      new AstVarRef{flp, varp, VAccess::READ}});
            ifp->addHereThisAsNext(assignp);
        }
    }
    //! Let a check in the tree compute its operands first. The large ones have a statement each,
    //! and a variable in `largeps`.
    void settleOperands(AstIf* ifp, FileLine* flp, std::vector<AstVar*>& largeps) {
        std::vector<AstAssign*> assignps;
        for (AstNode* nodep = ifp->thensp(); nodep; nodep = nodep->nextp()) {
            AstAssign* const assignp = VN_AS(nodep, Assign);
            const AstVar* const varp = VN_AS(assignp->lhsp(), VarRef)->varp();
            if (m_design.runCheckOperandps.count(varp)) assignps.push_back(assignp);
        }
        for (AstAssign* const assignp : assignps) {
            AstVar* const varp = VN_AS(assignp->lhsp(), VarRef)->varp();
            assignp->unlinkFrBack();
            if (assignp->rhsp()->nodeCount() > MAX_LOCAL_VALUE_NODES) {
                ifp->addHereThisAsNext(assignp);
                addVar(varp, flp);
                largeps.push_back(varp);
                continue;
            }
            std::vector<AstVarRef*> refps;
            ifp->foreach([&](AstVarRef* refp) {
                if (refp->varp() == varp) refps.push_back(refp);
            });
            for (AstVarRef* const refp : refps) {
                refp->replaceWith(assignp->rhsp()->cloneTree(false));
                VL_DO_DANGLING(refp->deleteTree(), refp);
            }
            VL_DO_DANGLING(assignp->deleteTree(), assignp);
        }
    }
    //! Put the checks of a process in the place of the marks
    void addTo(AstNodeProcedure* procedurep) {
        // Combinational logic runs before the first report, and clears its own flags. A flag that
        // is written elsewhere too would keep V3Dfg from taking the process apart.
        const AstAlways* const alwaysp = VN_CAST(procedurep, Always);
        const bool runsFirst = alwaysp && !alwaysp->sentreep();
        std::vector<const RunCheckSite*> holdps;  // Once each
        std::vector<std::pair<FileLine*, AstVar*>> startps;  // Variables with a value at the start
        foreachCheck(m_design, procedurep->stmtsp(), [&](RunCheck& check, AstComment* markp) {
            if (check.site == RunCheck::GUARD) {
                AstVar* const varp = addGuard(check.stmtp.get(), markp);
                if (check.holds) startps.emplace_back(varp->fileline(), varp);
                return;
            }
            RunCheckSite& site = m_design.runCheckSites[check.site];
            if (check.holds) {
                site.holds = true;
                if (std::find(holdps.cbegin(), holdps.cend(), &site) == holdps.cend()) {
                    holdps.push_back(&site);
                }
            }
            if (!check.holds || !runsFirst) site.starts = true;
            if (!site.placed) {
                site.placed = true;
                Place& place = m_places[site.key];
                if (place.siteps.empty()) m_order.push_back(site.key);
                place.siteps.push_back(&site);
            }
            AstIf* const ifp = check.stmtp->cloneTree(false);
            ifp->foreach([&](AstNode* nodep) { nodep->fileline(site.flp); });
            markp->replaceWith(ifp);
            std::vector<AstVar*> largeps;
            settleOperands(ifp, site.flp, largeps);
            keepValues(ifp, largeps);
            for (AstVar* const varp : largeps) {
                if (check.holds) startps.emplace_back(site.flp, varp);
            }
            VL_DO_DANGLING(markp->deleteTree(), markp);
        });
        // All of them, as a latch would keep V3Dfg from taking the process apart
        for (const RunCheckSite* const sitep : holdps) {
            startps.emplace_back(sitep->flp, sitep->flagp.get());
            for (const auto& valuep : sitep->valueps) {
                startps.emplace_back(sitep->flp, valuep.get());
            }
        }
        AstNodeStmt* clearsp = nullptr;
        for (const auto& pair : startps) {
            clearsp = AstNode::addNextNull<AstNodeStmt, AstNodeStmt>(
                clearsp, new AstAssign{
                             pair.first, new AstVarRef{pair.first, pair.second, VAccess::WRITE},
                             new AstConst{pair.first, AstConst::DTyped{}, pair.second->dtypep()}});
        }
        if (clearsp) procedurep->stmtsp()->addHereThisAsNext(clearsp);
    }
    //! What runs at the end of each time step
    AstNodeStmt* report(const Place& place) {
        const RunCheckSite& first = *place.siteps[0];
        FileLine* const flp = first.flp;
        AstVar* const countp = new AstVar{flp, VVarType::MODULETEMP,
                                          first.flagp->name() + "__count", VFlagLogicPacked{}, 64};
        const auto number
            = [&](uint64_t value) { return new AstConst{flp, AstConst::Unsized64{}, value}; };
        const auto count = [&]() { return read(first, countp); };
        m_modp->addStmtsp(countp);
        m_modp->addStmtsp(new AstInitialStatic{
            flp, new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE}, number(0)}});
        // Logic that holds has no moment of its own. How often a model is evaluated depends on the
        // test bench.
        const bool holds = std::any_of(place.siteps.cbegin(), place.siteps.cend(),
                                       [](const RunCheckSite* sitep) { return sitep->holds; });
        const char* const unit = holds ? " in %0d evaluations" : ": %0d times";
        m_modp->addStmtsp(new AstFinal{
            flp, new AstIf{flp, newTest(new AstGt{flp, count(), number(1)}),
                           new AstDisplay{flp, VDisplayType::DT_WARNING, first.what + unit,
                                          nullptr, count(), 'd'}}});
        AstIf* chainp = nullptr;
        AstNodeStmt* clearsp = nullptr;
        for (std::size_t i = place.siteps.size(); i-- > 0;) {
            const RunCheckSite& site = *place.siteps[i];
            AstNodeExpr* valuesp = nullptr;
            for (const auto& valuep : site.valueps) {
                valuesp = AstNode::addNextNull<AstNodeExpr, AstNodeExpr>(valuesp,
                                                                         read(site, valuep.get()));
            }
            AstNodeStmt* const showp = new AstIf{
                flp, newTest(new AstEq{flp, count(), number(0)}),
                new AstDisplay{flp, VDisplayType::DT_WARNING, site.text, nullptr, valuesp, 'd'}};
            AstNodeExpr* const nextp = new AstAdd{flp, count(), number(1)};
            nextp->dtypeFrom(countp);
            showp->addNext(new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE}, nextp});
            // As for an assertion, so that a test bench can turn them off during a reset
            AstNodeExpr* const enabledp
                = new AstCExpr{flp, AstCExpr::Pure{}, "vlSymsp->_vm_contextp__->assertOn()", 1};
            chainp = new AstIf{flp, read(site, site.flagp.get()), new AstIf{flp, enabledp, showp},
                               chainp};
            chainp->branchPred(VBranchPred::BP_UNLIKELY);
            if (!site.holds) clearsp = AstNode::addNextNull(clearsp, clear(site));
        }
        return AstNode::addNextNull<AstNodeStmt, AstNodeStmt>(chainp, clearsp);
    }

public:
    // CONSTRUCTORS
    RunChecks(Design& design, AstNodeModule* modp)
        : m_design{design}
        , m_modp{modp} {
        std::vector<AstNodeProcedure*> procedureps;
        for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            if (AstNodeProcedure* const procedurep = VN_CAST(nodep, NodeProcedure)) {
                procedureps.push_back(procedurep);
            }
        }
        for (AstNodeProcedure* const procedurep : procedureps) addTo(procedurep);
        AstNodeStmt* reportsp = nullptr;
        for (const std::string& key : m_order) {
            reportsp = AstNode::addNextNull(reportsp, report(m_places[key]));
        }
        if (!reportsp) return;
        modp->addStmtsp(new AstAlwaysPostponed{reportsp->fileline(), reportsp});
        for (const std::string& key : m_order) {
            for (RunCheckSite* const sitep : m_places[key].siteps) {
                // The flag starts as 0, whatever --x-initial gives to variables, before the
                // initial values that may have a check
                if (sitep->starts) {
                    modp->stmtsp()->addHereThisAsNext(
                        new AstInitialStatic{sitep->flp, clear(*sitep)});
                }
                modp->addStmtsp(sitep->flagp.release());
                for (auto& valuep : sitep->valueps) modp->addStmtsp(valuep.release());
            }
        }
    }
    ~RunChecks() = default;
};

void addRunChecks(Design& design) {
    if (design.runCheckFlags.empty()) return;
    for (AstNodeModule* const modp : design.moduleps) RunChecks{design, modp};
    design.runChecks.clear();
    design.runCheckFlags.clear();
    design.runCheckOperandps.clear();
    design.runCheckSites.clear();
}

}  // namespace vhdlnative
