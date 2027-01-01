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
// index or a resize, it adds a statement before the one being lowered, which sets a flag and keeps
// the values. So it runs where VHDL evaluates the expression.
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

//! Whether a check can be made here. What elaboration evaluates has errors of its own.
bool Lowering::canCheck() const {
    return m_modp && !VN_IS(m_modp, Package) && m_materializeLocals && !m_evaluating;
}
bool Lowering::checksIndex() const {
    return v3Global.opt.runtimeCheckIndex() && (canCheck() || (m_evaluating && m_evalChecks));
}

//! The variable that a statement only assigns under a condition, null if it does something else
static const AstVar* conditionalVarp(const AstNode* nodep) {
    const AstIf* const ifp = VN_CAST(nodep, If);
    const AstAssign* const assignp = ifp ? VN_CAST(ifp->thensp(), Assign) : nullptr;
    const AstVarRef* const refp = assignp ? VN_CAST(assignp->lhsp(), VarRef) : nullptr;
    return refp ? refp->varp() : nullptr;
}
//! Whether a statement is a check
static bool isCheck(const Design& design, const AstNode* nodep) {
    return design.runCheckFlags.count(conditionalVarp(nodep));
}
//! The checks in these statements, and if `operands`, what computes the operands of them
static std::vector<AstIf*> checksIn(const Design& design, AstNode* nodesp, bool operands) {
    std::vector<AstIf*> checkps;
    if (design.runCheckFlags.empty() || !nodesp) return checkps;
    nodesp->foreachAndNext([&](AstIf* ifp) {
        const AstVar* const varp = conditionalVarp(ifp);
        if (design.runCheckFlags.count(varp)
            || (operands && design.runCheckOperandps.count(varp))) {
            checkps.push_back(ifp);
        }
    });
    return checkps;
}
//! Whether statements do nothing but check
bool Lowering::onlyChecks(const AstNode* nodesp) const {
    for (; nodesp; nodesp = nodesp->nextp()) {
        if (m_designp->runCheckFlags.empty() || !isCheck(*m_designp, nodesp)) return false;
    }
    return true;
}

static AstNodeExpr* newTest(AstNodeExpr* exprp) {
    exprp->dtypep(exprp->findBitDType());
    return exprp;
}

static void guardCheck(AstIf* ifp, const AstNodeExpr* condp, bool holds) {
    FileLine* const flp = ifp->fileline();
    AstNodeExpr* guardp = const_cast<AstNodeExpr*>(condp)->cloneTree(false);
    if (!holds) guardp = newTest(new AstLogNot{flp, guardp});
    AstNodeExpr* const badp = ifp->condp()->unlinkFrBack();
    ifp->condp(newTest(new AstLogAnd{flp, guardp, badp}));
}
//! Let the checks in these statements only count where a condition holds, or where it does not.
//! True if there are any.
bool Lowering::guardChecks(AstNode* nodesp, const AstNodeExpr* condp, bool holds) const {
    const std::vector<AstIf*> checkps = checksIn(*m_designp, nodesp, true);
    for (AstIf* const ifp : checkps) guardCheck(ifp, condp, holds);
    return !checkps.empty();
}

//! Check something before the statement being lowered. `text` has a place for each of `valueps`,
//! and `what` is for the number of times.
void Lowering::addCheck(FileLine* flp, const std::string& text, const std::string& what,
                        AstNodeExpr* badp, const std::vector<AstNodeExpr*>& valueps) {
    if (m_evaluating) {
        // The call then runs, and reports it there
        AstConst* const constp = foldStatic(badp);
        if (constp && constp->num().isTrue()) unsupportedError(flp, "index out of range");
        if (constp) constp->deleteTree();
        badp->deleteTree();
        for (AstNodeExpr* const valuep : valueps) valuep->deleteTree();
        return;
    }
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
        // Coverage is about the design. No register reads the variables, so '=' is right for them.
        FileLine* const quietFlp = new FileLine{flp};
        quietFlp->coverageOn(false);
        quietFlp->modifyWarnOff(V3ErrorCode::BLKSEQ, true);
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
    addGuarded(new AstIf{flp, badp, stmtsp});
}

//! Add a statement before the one being lowered, which only runs where the latter gets to it
void Lowering::addGuarded(AstIf* ifp) {
    for (const CheckGuard* guardp = m_checkGuardp; guardp; guardp = guardp->m_outerp) {
        guardCheck(ifp, guardp->m_condp, guardp->m_holds);
    }
    addPendingStmt(ifp);
}

//! An index that is checked, and so is read several times. Where the check does not run, such as
//! next to a clock without an edge, the process does not read it, as without the check.
AstNodeExpr* Lowering::holdIndex(AstNodeExpr* indexp) {
    if (!m_materializeLocals || indexp->nodeCount() <= MAX_LOCAL_VALUE_NODES) return indexp;
    FileLine* const flp = new FileLine{indexp->fileline()};
    flp->coverageOn(false);
    AstConst* const zerop = new AstConst{flp, AstConst::DTyped{}, indexp->dtypep()};
    zerop->dtypep(indexp->dtypep());  // With its sign
    AstNodeExpr* const refp = holdInTemp(flp, "index", zerop);
    AstVar* const varp = VN_AS(refp, VarRef)->varp();
    m_designp->runCheckOperandps.insert(varp);
    addGuarded(
        new AstIf{flp, new AstConst{flp, AstConst::BitTrue{}},
                  newVariableAssign(flp, new AstVarRef{flp, varp, VAccess::WRITE}, indexp)});
    return refp;
}

//! Put marks in the place of the checks in a process, whose statements are complete. `stmtsp` is
//! the first one.
void Lowering::markChecks(AstNodeStmt*& stmtsp) {
    for (AstIf* const ifp : checksIn(*m_designp, stmtsp, false)) {
        const AstVar* const flagp = VN_AS(VN_AS(ifp->thensp(), Assign)->lhsp(), VarRef)->varp();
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
        m_designp->runChecks.push_back(RunCheck{m_designp->runCheckFlags.at(flagp),
                                                std::unique_ptr<AstIf, NodeDeleter>{ifp}, false});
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

//! Check an index of a value of `type`, or of a slice of that with the bounds `withinp`. The index
//! stays that of the caller.
void Lowering::checkIndex(FileLine* flp, AstNodeExpr*& indexp, const VType& type,
                          const CheckBounds* withinp) {
    const CheckBounds own = boundsOf(flp, type);
    const CheckBounds& bounds = withinp ? *withinp : own;
    const int64_t largest = largestIndex(indexp);
    if (largest >= 0 && alwaysIn(bounds, 0, largest)) return;
    if (const AstConst* const constp = VN_CAST(indexp, Const)) {
        if (alwaysIn(bounds, constp->toSInt(), constp->toSInt())) return;
    }
    indexp = holdIndex(indexp);
    std::vector<AstNodeExpr*> valueps{indexp->cloneTree(false)};
    const std::string range = rangeText(bounds, valueps);
    addCheck(flp, "Index %0d is out of range " + range, "Index out of range" + fixedText(bounds),
             newOutside(indexp, bounds), valueps);
}
//! Check a slice. The bounds of a null slice need not be in the array (IEEE 1076-2008 8.5).
void Lowering::checkSlice(FileLine* flp, const CheckBounds& slice, const VType& type,
                          const CheckBounds* withinp) {
    const CheckBounds own = boundsOf(flp, type);
    const CheckBounds& bounds = withinp ? *withinp : own;
    const AstConst* const leftp = VN_CAST(slice.leftp.get(), Const);
    const AstConst* const rightp = VN_CAST(slice.rightp.get(), Const);
    if (leftp && rightp) {
        const int64_t low = (slice.ascending ? leftp : rightp)->toSInt();
        const int64_t high = (slice.ascending ? rightp : leftp)->toSInt();
        if (low > high || alwaysIn(bounds, low, high)) return;
    }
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
             valueps);
}
//! Check a slice of `length` elements at a right bound, which stays that of the caller
void Lowering::checkSliceAt(FileLine* flp, AstNodeExpr*& rightp, int64_t length, bool ascending,
                            const VType& type, const CheckBounds* withinp) {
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
    rightp = holdIndex(rightp);
    const auto right = [&]() { return rightp->cloneTree(false); };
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
    AstNodeExpr* const leftp = lowerExpr(*outer.b, &index);
    AstNodeExpr* const rightp = lowerExpr(*outer.c, &index);
    CheckBounds slice{leftp, rightp, outer.text != "downto"};
    if (!leftp || !rightp || !typeOfDType(leftp->dtypep()).isInt()
        || !typeOfDType(rightp->dtypep()).isInt()) {
        return false;
    }
    checkSlice(outer.flp, slice, type, &bounds);
    bounds = std::move(slice);
    return true;
}

//! Check that a signed number keeps its value with fewer bits. Both stay those of the caller.
void Lowering::checkResize(FileLine* flp, const AstNodeExpr* valuep, const AstNodeExpr* resultp) {
    if (!v3Global.opt.runtimeCheckResize() || !canCheck() || VN_IS(valuep, Const)) return;
    const auto copy = [](const AstNodeExpr* exprp) {
        return const_cast<AstNodeExpr*>(exprp)->cloneTree(false);
    };
    // The result has the sign, so it is the same number if the bits left out are equal to that
    const int low = resultp->width() - 1;
    const auto top = [&]() { return new AstSel{flp, copy(valuep), low, valuep->width() - low}; };
    AstNodeExpr* const mixedp
        = newTest(new AstLogAnd{flp, newTest(new AstRedOr{flp, top()}),
                                newTest(new AstLogNot{flp, newTest(new AstRedAnd{flp, top()})})});
    addCheck(flp, "Resize of %0d to " + std::to_string(resultp->width()) + " bits gives %0d",
             "Resize to " + std::to_string(resultp->width()) + " bits changed the value", mixedp,
             {copy(valuep), copy(resultp)});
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
    //! Let a check in the tree store its values with conditional expressions, not in a branch.
    //! V3Life forgets the constant value of a variable that a branch reads, such as an index in an
    //! unrolled loop, and V3Dfg needs that.
    static void keepValues(AstIf* ifp) {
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
    //! Put the checks of a process in the place of the marks
    void addTo(AstNodeProcedure* procedurep) {
        // Combinational logic runs before the first report, and clears its own flags. A flag that
        // is written elsewhere too would keep V3Dfg from taking the process apart.
        const AstAlways* const alwaysp = VN_CAST(procedurep, Always);
        const bool runsFirst = alwaysp && !alwaysp->sentreep();
        std::vector<const RunCheckSite*> holdps;  // Once each
        foreachCheck(m_design, procedurep->stmtsp(), [&](RunCheck& check, AstComment* markp) {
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
            keepValues(ifp);
            VL_DO_DANGLING(markp->deleteTree(), markp);
        });
        for (const RunCheckSite* const sitep : holdps) {
            // The values too, as a latch would keep V3Dfg from taking the process apart
            AstNodeStmt* const clearsp = clear(*sitep);
            for (const auto& valuep : sitep->valueps) {
                clearsp->addNext(new AstAssign{
                    sitep->flp, new AstVarRef{sitep->flp, valuep.get(), VAccess::WRITE},
                    new AstConst{sitep->flp, AstConst::DTyped{}, valuep->dtypep()}});
            }
            procedurep->stmtsp()->addHereThisAsNext(clearsp);
        }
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
