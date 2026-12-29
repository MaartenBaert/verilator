// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend lowering: fixed-point types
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
// Lowers the sfixed and ufixed types of IEEE 1076-2008 fixed_pkg. A fixed-point
// value is a signed or unsigned vector whose index range (left downto right) places
// the binary point: bit `i` weighs 2**i. The operators and conversions below work on
// the vector bits, aligned onto the grid the result bounds name.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlNativeLowerImpl.h"

#include <algorithm>
#include <cmath>

namespace vhdlnative {

//======================================================================
// Types

VType Lowering::fixedType(FileLine* flp, bool isSigned, int left, int right) const {
    VType type = vectorType(flp, VBasicDTypeKwd::LOGIC,
                            isSigned ? VSigning::SIGNED : VSigning::UNSIGNED, left - right + 1);
    type.setBounds(left, right, false);
    type.elemWidth = 1;
    type.basep = isSigned ? m_std.sfixedp : m_std.ufixedp;
    return type;
}

bool isFixedMark(const std::string& mark) {
    return mark == "sfixed" || mark == "ufixed" || mark == "u_sfixed" || mark == "u_ufixed";
}

//! Whether elaboration fixes the binary point of a value; reports it otherwise
bool Lowering::fixedPointKnown(FileLine* flp, const VType& type) {
    if (!type.hasStaticBounds()) {
        unsupportedError(flp, "fixed-point value whose bounds are not static");
        return false;
    }
    if (type.ascending && type.length()) {  // So has a literal, from the lowest integer up
        flp->v3error("VHDL: a fixed-point value needs a descending range.");
        return false;
    }
    return true;
}

//! The type of a result, whose index range follows from the rule of the table. That it is a null
//! array is an error unless the operands make it one.
bool Lowering::fixedResult(const Expr& expr, bool mayBeNull, VType& type) {
    openType(expr.flp, expr.basep, type);
    if (!ruleBounds(expr, 0, type) || !type.hasStaticBounds()) {
        unsupportedError(expr.flp, "'" + expr.text + "' whose result range is not static");
        return false;
    }
    type.width = static_cast<int>(type.length());
    if (!type.width && !mayBeNull) {
        expr.flp->v3error("VHDL: the result of '" + expr.text + "' has a null range.");
        return false;
    }
    type.dtp = type.width ? findVectorWidth(expr.flp, type.kwd, type.signing, type.width)
                          : nullArrayDType(expr.flp, type.kwd, type.signing);
    return true;
}

AstNodeExpr* Lowering::noteFixed(const Expr& expr, AstNodeExpr* nodep, const VType& type) {
    m_exprTypes[expr.serial] = LoweredType{nodep, type};
    return nodep;
}

//======================================================================
// Building blocks

//! The value on the bit grid (high downto low): extended above by its sign or zeros,
//! with zeros below
AstNodeExpr* Lowering::fixedAlign(FileLine* flp, AstNodeExpr* valuep, const VType& type, int high,
                                  int low) {
    const int width = high - low + 1;
    const VType wide = vectorType(flp, VBasicDTypeKwd::LOGIC, type.signing, width);
    AstNodeExpr* resultp = resizeExpr(valuep, wide, flp);
    const int shift = type.staticRight() - low;
    if (shift > 0) {
        resultp = new AstShiftL{flp, resultp, makeIntConst(flp, shift), width};
        resultp->dtypep(wide.dtp);
    }
    return resultp;
}

//! The bits [lsb +: width] of an expression as an unsigned vector
AstNodeExpr* Lowering::fixedSel(FileLine* flp, AstNodeExpr* fromp, int lsb, int width) {
    AstSel* const selp = new AstSel{flp, fromp, lsb, width};
    selp->dtypep(width == 1
                     ? findBasic(flp, VBasicDTypeKwd::LOGIC)
                     : findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, width));
    return selp;
}

//! resize (IEEE 1076-2008 fixed_pkg): the argument rounded (half to even) onto the bits
//! `right` and above, then saturated or wrapped into `left downto right`
AstNodeExpr* Lowering::fixedResize(FileLine* flp, AstNodeExpr* argp, const VType& at, int left,
                                   int right, bool saturate, bool round) {
    const bool isSigned = at.isSigned();
    const VSigning signing = isSigned ? VSigning::SIGNED : VSigning::UNSIGNED;
    const int width = left - right + 1;
    const int argWidth = at.width;
    const int shift = right - at.staticRight();  // Positive: low bits of the argument are dropped
    // Room for the argument scaled up, the target and the carry of a rounding increment
    const int work = std::max(argWidth + std::max(-shift, 0), width) + 2;
    const VType workType = vectorType(flp, VBasicDTypeKwd::LOGIC, signing, work);
    // Rounding only applies when the dropped bits start inside the argument
    const bool rounds = round && shift > 0 && shift <= argWidth;
    AstNodeExpr* halfp = nullptr;
    AstNodeExpr* stickyp = nullptr;
    if (rounds) {
        halfp = fixedSel(flp, argp->cloneTree(false), shift - 1, 1);
        if (shift >= 2) {
            stickyp
                = makeReduction(flp, fixedSel(flp, argp->cloneTree(false), 0, shift - 1), "or");
        }
    }
    AstNodeExpr* qp = resizeExpr(argp, workType, flp);
    if (shift < 0) {
        qp = new AstShiftL{flp, qp, makeIntConst(flp, -shift), work};
        qp->dtypep(workType.dtp);
    } else if (shift > 0) {
        AstConst* const amountp = makeIntConst(flp, std::min(shift, argWidth));
        if (isSigned) {
            qp = new AstShiftRS{flp, qp, amountp, work};
        } else {
            qp = new AstShiftR{flp, qp, amountp, work};
        }
        qp->dtypep(workType.dtp);
    }
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    if (rounds) {
        // Increment when the first dropped bit is set and either a lower dropped bit is
        // set or the kept least significant bit is (round half to even)
        AstNodeExpr* tiep = fixedSel(flp, qp->cloneTree(false), 0, 1);
        if (stickyp) {
            tiep = new AstOr{flp, stickyp, tiep};
            tiep->dtypep(bitDtp);
        }
        AstNodeExpr* incp = new AstAnd{flp, halfp, tiep};
        incp->dtypep(bitDtp);
        AstNodeExpr* const widep = new AstExtend{flp, incp, work};
        widep->dtypep(workType.dtp);
        qp = new AstAdd{flp, qp, widep};
        qp->dtypep(workType.dtp);
    }
    const VType resultType = fixedType(flp, isSigned, left, right);
    AstNodeExpr* const lowp = fixedSel(flp, qp->cloneTree(false), 0, width);
    lowp->dtypep(resultType.dtp);
    if (!saturate) {
        qp->deleteTree();
        return lowp;
    }
    const std::string ones(static_cast<size_t>(width), '1');
    const std::string zeros(static_cast<size_t>(width - 1), '0');
    const std::string highOnes(static_cast<size_t>(width - 1), '1');
    AstNodeExpr* condp = nullptr;
    AstNodeExpr* satp = nullptr;
    if (!isSigned) {
        // An unsigned value overflows when any bit above the target is set
        condp = new AstNot{flp, makeReduction(flp, fixedSel(flp, qp, width, work - width), "or")};
        satp = makeBitsConst(flp, resultType.dtp, ones);
    } else {
        // A signed value fits when the bits from the target's sign upward all agree
        AstNodeExpr* const topp = fixedSel(flp, qp->cloneTree(false), width - 1, work - width + 1);
        AstNodeExpr* const nonzerop = makeReduction(flp, topp->cloneTree(false), "or");
        AstNodeExpr* const allonesp = makeReduction(flp, topp, "and");
        AstNodeExpr* const notZerop = new AstNot{flp, nonzerop};
        notZerop->dtypep(bitDtp);
        condp = new AstOr{flp, notZerop, allonesp};
        // A negative overflow saturates to the most negative value
        AstCond* const signedSatp = new AstCond{
            flp, fixedSel(flp, qp, work - 1, 1), makeBitsConst(flp, resultType.dtp, "1" + zeros),
            makeBitsConst(flp, resultType.dtp, "0" + highOnes)};
        signedSatp->dtypep(resultType.dtp);
        satp = signedSatp;
    }
    condp->dtypep(bitDtp);  // True when the value fits
    AstCond* const resultp = new AstCond{flp, condp, lowp, satp};
    resultp->dtypep(resultType.dtp);
    return resultp;
}

//======================================================================
// Operators

//! An operator, or `maximum` and `minimum`, of two operands
AstNodeExpr* Lowering::lowerFixedBinary(const Expr& expr, const Expr& lhs, const Expr& rhs) {
    FileLine* const flp = expr.flp;
    // A matching relation of the order compares like the plain one, except for metavalues
    const std::string op = expr.text[0] == '?' && expr.text != "?=" && expr.text != "?/="
                               ? expr.text.substr(1)
                               : expr.text;
    const bool relational
        = op == "=" || op == "/=" || op == "<" || op == "<=" || op == ">" || op == ">=";
    const bool minMax = op == "maximum" || op == "minimum";
    if (!relational && !minMax && op != "+" && op != "-" && op != "*") {
        unsupportedError(flp, "fixed-point operator '" + op + "'");
        return nullptr;
    }
    struct Operand final {
        const Expr& expr;
        const TypeDef* const typep;  // Of the formal
        AstNodeExpr* nodep = nullptr;
        VType type = {};
        double real = 0;
    };
    const std::vector<Declaration::Formal>& formals = expr.declp->targetp()->formals;
    Operand l{lhs, formals[0].typep};
    Operand r{rhs, formals[1].typep};
    const auto drop = [&]() -> AstNodeExpr* {
        if (l.nodep) l.nodep->deleteTree();
        if (r.nodep) r.nodep->deleteTree();
        return nullptr;
    };
    bool nullOperand = false;
    for (Operand* const operandp : {&l, &r}) {
        if (operandp->typep->isReal() && evalReal(operandp->expr, operandp->real)) continue;
        operandp->nodep = lowerExpr(operandp->expr, nullptr);
        if (!operandp->nodep) return drop();
        if (operandp->typep->kind != TypeDef::ARRAY) continue;
        operandp->type = typeOfLowered(operandp->expr, operandp->nodep);
        if (!fixedPointKnown(flp, operandp->type)) return drop();
        nullOperand |= !operandp->type.length();
    }
    const VType fixed = l.type.isVector() ? l.type : r.type;
    const bool isSigned = fixed.isSigned();
    VType resultType;
    if (relational) {
        if (nullOperand) {  // The rule of the table gives the value
            drop();
            return bitConst(flp, '0');
        }
    } else {
        if (!fixedResult(expr, true, resultType)) return drop();
        if (!resultType.width) {  // Also of a number beside bits that all weigh less than 1
            if (hasEffects(expr)) {
                unsupportedError(flp,
                                 "operand with an effect of '" + op + "', beside a null array");
            }
            drop();
            return noteFixed(expr, makeNullArray(flp, resultType.dtp), resultType);
        }
    }
    // A number takes the bounds of the operand beside it. An integer that is computed with has all
    // bits from 0 up instead (fixed_generic_pkg-body: `l + to_ufixed(r, l'high, 0)`).
    for (Operand* const operandp : {&l, &r}) {
        if (operandp->type.isVector()) continue;
        const bool real = operandp->typep->isReal();
        const int left = fixed.staticLeft();
        const int right = real || relational || minMax ? fixed.staticRight() : 0;
        operandp->type = fixedType(flp, isSigned, left, right);
        if (!real) {
            operandp->nodep = fixedResize(flp, operandp->nodep, fixedType(flp, isSigned, 31, 0),
                                          left, right, true, true);
        } else if (operandp->nodep) {
            operandp->nodep = fixedFromRealValue(flp, operandp->nodep, operandp->type, true, true,
                                                 FIXED_GUARD_BITS);
        } else {
            operandp->nodep = fixedConstFromReal(flp, operandp->real, operandp->type, true, true,
                                                 FIXED_GUARD_BITS);
        }
    }
    if (op == "*") {
        // The operands are only extended: the product's weights are the sums of theirs
        l.nodep = resizeExpr(l.nodep, resultType, flp);
        r.nodep = resizeExpr(r.nodep, resultType, flp);
    } else {
        const int high = relational ? std::max(l.type.staticLeft(), r.type.staticLeft())
                                    : resultType.staticLeft();
        const int low = relational ? std::min(l.type.staticRight(), r.type.staticRight())
                                   : resultType.staticRight();
        l.nodep = fixedAlign(flp, l.nodep, l.type, high, low);
        r.nodep = fixedAlign(flp, r.nodep, r.type, high, low);
    }
    if (relational) return makeComparison(flp, op, l.nodep, r.nodep, isSigned);
    AstNodeExpr* resultp = nullptr;
    if (minMax) {
        resultp = makeMinMax(flp, l.nodep, r.nodep, op == "maximum");
    } else if (op == "+") {
        resultp = new AstAdd{flp, l.nodep, r.nodep};
    } else if (op == "-") {
        resultp = new AstSub{flp, l.nodep, r.nodep};
    } else {
        resultp = isSigned ? static_cast<AstNodeExpr*>(new AstMulS{flp, l.nodep, r.nodep})
                           : static_cast<AstNodeExpr*>(new AstMul{flp, l.nodep, r.nodep});
    }
    resultp->dtypep(resultType.dtp);
    return noteFixed(expr, resultp, resultType);
}

AstNodeExpr* Lowering::lowerFixedUnary(FileLine* flp, const Expr& expr, AstNodeExpr* operandp,
                                       const VType& type) {
    if (expr.text != "-" && expr.text != "abs") {
        unsupportedError(flp, "fixed-point operator '" + expr.text + "'");
        operandp->deleteTree();
        return nullptr;
    }
    VType resultType;
    if (!fixedPointKnown(flp, type) || !fixedResult(expr, true, resultType)) {
        operandp->deleteTree();
        return nullptr;
    }
    if (!resultType.width) {
        replaceByNullResult(expr, operandp, makeNullArray(flp, resultType.dtp));
        return noteFixed(expr, operandp, resultType);
    }
    // The negation of the most negative value needs one more integer bit
    AstNodeExpr* const valuep
        = fixedAlign(flp, operandp, type, resultType.staticLeft(), resultType.staticRight());
    AstNodeExpr* resultp = new AstNegate{flp, valuep->cloneTree(false)};
    resultp->dtypep(resultType.dtp);
    if (expr.text == "abs") {
        AstCond* const condp
            = new AstCond{flp, fixedSel(flp, valuep->cloneTree(false), resultType.width - 1, 1),
                          resultp, valuep};
        condp->dtypep(resultType.dtp);
        resultp = condp;
    } else {
        valuep->deleteTree();
    }
    return noteFixed(expr, resultp, resultType);
}

//======================================================================
// Functions

//! Whether an operator or a function is one of the fixed-point packages that lowers here
bool Lowering::isFixedFunction(const Expr& expr) {
    const std::string& package = standardPackage(expr);
    if (package != "fixed_pkg" && package != "fixed_generic_pkg") return false;
    const std::string& name = expr.text;
    return expr.kind == Expr::BINARY || name == "resize" || name == "to_sfixed"
           || name == "to_ufixed" || name == "to_slv" || name == "to_sulv" || name == "to_signed"
           || name == "to_unsigned" || name == "to_integer" || name == "maximum"
           || name == "minimum";
}

//! A static real converted as to_ufixed and to_sfixed do it (fixed_generic_pkg-body): the
//! magnitude truncated onto `guard` bits below the result, negated, then rounded by resize
AstNodeExpr* Lowering::fixedConstFromReal(FileLine* flp, double real, const VType& type,
                                          bool saturate, bool round, int guard) {
    const bool isSigned = type.isSigned();
    const double limit = std::ldexp(1.0, type.staticLeft() + (isSigned ? 0 : 1));
    double magnitude = std::fabs(real);
    if (!isSigned && real < 0) magnitude = 0;
    if (saturate && (real >= limit || (isSigned && real < -limit))) {
        std::string bits(static_cast<size_t>(type.width), isSigned && real < 0 ? '0' : '1');
        if (isSigned) bits[0] = real < 0 ? '1' : '0';
        return makeBitsConst(flp, type.dtp, bits);
    }
    magnitude = std::fmod(magnitude, std::ldexp(1.0, type.staticLeft() + 1));
    const VType wide = fixedType(flp, isSigned, type.staticLeft() + (isSigned ? 1 : 0),
                                 type.staticRight() - guard);
    V3Number num{flp, wide.width, 0u};
    bool negate = false;  // Two's complement: invert every bit above the lowest set one
    for (int i = 0; i < wide.width; ++i) {
        const bool bit
            = std::fmod(std::floor(std::ldexp(magnitude, -(wide.staticRight() + i))), 2.0) != 0;
        if (bit != negate) num.setBit(i, '1');
        if (bit && isSigned && real < 0) negate = true;
    }
    AstConst* const widep = new AstConst{flp, num};
    widep->dtypep(wide.dtp);
    AstNodeExpr* const resizedp = fixedResize(flp, widep, wide, type.staticLeft(),
                                              type.staticRight(), saturate, round && guard > 0);
    AstConst* const constp = foldStatic(resizedp);
    UASSERT_OBJ(constp, resizedp, "Constant real conversion did not fold");
    if (constp != resizedp) resizedp->deleteTree();
    return constp;
}

//! The same conversion of a value only known at run time
AstNodeExpr* Lowering::fixedFromRealValue(FileLine* flp, AstNodeExpr* realp, const VType& type,
                                          bool saturate, bool round, int guard) {
    const bool isSigned = type.isSigned();
    const VType wide = fixedType(flp, isSigned, type.staticLeft() + (isSigned ? 1 : 0),
                                 type.staticRight() - guard);
    AstNodeDType* const realDtp = findBasic(flp, VBasicDTypeKwd::DOUBLE);
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    const auto typed = [](AstNodeExpr* nodep, AstNodeDType* dtp) {
        nodep->dtypep(dtp);
        return nodep;
    };
    const auto number = [&](double value) {
        return typed(new AstConst{flp, AstConst::RealDouble{}, value}, realDtp);
    };
    // Both are read many times, so hold them where there is a statement to hold them in
    if (m_materializeLocals) realp = holdInTemp(flp, "real", realp);
    const auto value = [&]() { return realp->cloneTree(false); };
    const auto negative = [&]() { return typed(new AstLtD{flp, value(), number(0)}, bitDtp); };
    AstNodeExpr* const otherp
        = isSigned ? typed(new AstNegateD{flp, value()}, realDtp) : number(0);
    AstNodeExpr* magp = typed(new AstCond{flp, negative(), otherp, value()}, realDtp);
    // Out of range values wrap; saturation replaces them below
    const double modulus = std::ldexp(1.0, type.staticLeft() + 1);
    AstNodeExpr* quotp = typed(new AstDivD{flp, magp->cloneTree(false), number(modulus)}, realDtp);
    quotp = typed(new AstFloorD{flp, quotp}, realDtp);
    quotp = typed(new AstMulD{flp, quotp, number(modulus)}, realDtp);
    magp = typed(new AstSubD{flp, magp, quotp}, realDtp);
    magp = typed(new AstMulD{flp, magp, number(std::ldexp(1.0, -wide.staticRight()))}, realDtp);
    magp = typed(new AstFloorD{flp, magp}, realDtp);
    AstNodeExpr* bitsp = typed(new AstRToIRoundS{flp, magp}, wide.dtp);
    if (isSigned) {
        AstNodeExpr* const negp = typed(new AstNegate{flp, bitsp->cloneTree(false)}, wide.dtp);
        bitsp = typed(new AstCond{flp, negative(), negp, bitsp}, wide.dtp);
    }
    if (m_materializeLocals) bitsp = holdInTemp(flp, "fixed", bitsp);
    AstNodeExpr* resultp = fixedResize(flp, bitsp, wide, type.staticLeft(), type.staticRight(),
                                       saturate, round && guard > 0);
    if (saturate) {
        const double limit = std::ldexp(1.0, type.staticLeft() + (isSigned ? 0 : 1));
        AstNodeExpr* outsidep = typed(new AstGteD{flp, value(), number(limit)}, bitDtp);
        const std::string ones(static_cast<size_t>(type.width - 1), '1');
        const std::string zeros(static_cast<size_t>(type.width - 1), '0');
        AstNodeExpr* satp = nullptr;
        if (isSigned) {
            AstNodeExpr* const belowp = typed(new AstLtD{flp, value(), number(-limit)}, bitDtp);
            outsidep = typed(new AstLogOr{flp, outsidep, belowp}, bitDtp);
            satp = typed(new AstCond{flp, negative(), makeBitsConst(flp, type.dtp, "1" + zeros),
                                     makeBitsConst(flp, type.dtp, "0" + ones)},
                         type.dtp);
        } else {
            satp = makeBitsConst(flp, type.dtp, "1" + ones);
        }
        resultp = typed(new AstCond{flp, outsidep, satp, resultp}, type.dtp);
    }
    realp->deleteTree();
    return m_materializeLocals ? holdInTemp(flp, "converted", resultp) : resultp;
}

AstNodeExpr* Lowering::lowerFixedCall(const Expr& expr) {
    FileLine* const flp = expr.flp;
    const std::string& fn = expr.text;
    const std::vector<ExprP>& argsp = expr.args;
    if (fn == "maximum" || fn == "minimum") return lowerFixedBinary(expr, *argsp[0], *argsp[1]);
    // The styles are the last formals
    const std::vector<Declaration::Formal>& formals = expr.declp->targetp()->formals;
    int64_t wrap = 0;  // fixed_pkg's defaults: fixed_saturate, fixed_round and fixed_guard_bits
    int64_t truncate = 0;
    int64_t guard = FIXED_GUARD_BITS;
    bool nullOperand = false;
    for (size_t i = 1; i < argsp.size(); ++i) {
        const Declaration::Formal& formal = formals[expr.formalOf(i)];
        int64_t* const stylep = formal.name == "overflow_style" ? &wrap
                                : formal.name == "round_style"  ? &truncate
                                : formal.name == "guard_bits"   ? &guard
                                                                : nullptr;
        if (stylep) {
            if (!evalInt(*argsp[i], *stylep) || *stylep < 0) {
                unsupportedError(argsp[i]->flp, formal.name + " that is not static");
                return nullptr;
            }
        } else if (formal.typep->kind == TypeDef::ARRAY) {  // It only gives the range
            AstNodeExpr* const sizep = lowerExpr(*argsp[i], nullptr);
            if (!sizep) return nullptr;
            nullOperand |= !typeOfLowered(*argsp[i], sizep).length();
            sizep->deleteTree();
        }
    }
    const bool saturate = !wrap;
    const bool round = !truncate;
    double real = 0;
    const bool realArg = formals[0].typep->isReal();
    AstNodeExpr* valuep = nullptr;
    VType type;
    if (!realArg || !evalReal(*argsp[0], real)) {
        valuep = lowerExpr(*argsp[0], nullptr);
        if (!valuep) return nullptr;
        type = typeOfLowered(*argsp[0], valuep);
    }
    const bool fixedArg = isFixedType(type);
    if (type.isVector()) nullOperand |= !type.length();
    const bool toBits = fn == "to_slv" || fn == "to_sulv";
    VType resultType;
    if ((fixedArg && !toBits && !fixedPointKnown(flp, type))
        || (fn != "to_integer" && !fixedResult(expr, nullOperand, resultType))) {
        if (valuep) valuep->deleteTree();
        return nullptr;
    }
    if (fn == "to_integer") {
        // The integer part, rounded and saturated like a resize. The package gives 0 for bits that
        // all weigh less than a half, also for a negative value.
        if (nullOperand || type.staticLeft() < -1) {
            if (!nullOperand && hasEffects(expr)) {
                unsupportedError(flp, "operand with an effect of 'to_integer', whose result is 0");
            }
            valuep->deleteTree();
            return makeIntConst(flp, 0);
        }
        const int size = type.isSigned() ? 32 : 31;
        AstNodeExpr* const resizedp = fixedResize(flp, valuep, type, size - 1, 0, saturate, round);
        const VType numeric = vectorType(flp, VBasicDTypeKwd::LOGIC, type.signing, size);
        return resizeExpr(resizeExpr(resizedp, numeric, flp), intType(flp), flp);
    }
    if (!resultType.width) {
        AstNodeExpr* const nullp = makeNullArray(flp, resultType.dtp);
        if (valuep) {
            replaceByNullResult(expr, valuep, nullp);
        } else {
            valuep = nullp;
        }
        return noteFixed(expr, valuep, resultType);
    }
    const int left = resultType.staticLeft();
    const int right = resultType.staticRight();
    if (realArg) {
        const int guardBits = static_cast<int>(guard);
        AstNodeExpr* const resultp
            = valuep ? fixedFromRealValue(flp, valuep, resultType, saturate, round, guardBits)
                     : fixedConstFromReal(flp, real, resultType, saturate, round, guardBits);
        return noteFixed(expr, resultp, resultType);
    }
    if (fixedArg && !toBits && fn != "to_sfixed") {  // resize, to_signed and to_unsigned
        valuep = fixedResize(flp, valuep, type, left, right, saturate, round);
    } else if (fixedArg && !toBits) {  // From ufixed, with a sign
        valuep = fixedAlign(flp, valuep, type, left, right);
    } else if (type.isInt() || type.signing != VSigning::NOSIGN) {
        // A number, with a signed or unsigned value as bits `length-1 downto 0`
        const VType number = fixedType(flp, resultType.isSigned(),
                                       type.isInt() ? 31 : static_cast<int>(type.length()) - 1, 0);
        if (!toBits) valuep = fixedResize(flp, valuep, number, left, right, saturate, round);
    } else if (type.width != resultType.width) {  // The bits of any other vector
        flp->v3error("VHDL: " + fn + " argument has " + std::to_string(type.width)
                     + " bits, but the result bounds name " + std::to_string(resultType.width)
                     + ".");
        valuep->deleteTree();
        return nullptr;
    }
    return noteFixed(expr, resizeExpr(valuep, resultType, flp), resultType);
}

}  // namespace vhdlnative
