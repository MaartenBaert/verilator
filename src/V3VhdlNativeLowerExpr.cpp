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
// Lowers VHDL expressions into the V3 AST
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Error.h"
#include "V3FileLine.h"
#include "V3VhdlNativeLower.h"
#include "V3VhdlNativeLowerImpl.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vhdlnative {

AstNodeExpr* Lowering::lowerCharLiteral(FileLine* flp, const Expr& expr, const VType& type) {
    if (type.kind == VType::ENUM) {
        return makeEnumConst(flp, type, type.indexOf(std::string{"'"} + expr.charValue + "'"));
    }
    if (type.isCharacter()) {
        return makeVectorConst(flp, type, static_cast<unsigned char>(expr.charValue));
    }
    return makeBitsConst(flp, type.dtp, std::string(1, vhdlLogicBit(expr.charValue)));
}

//! A string literal has the characters that its element type has as literals (IEEE 1076-2008
//! 9.3.2). Its index range starts at the left bound of the index subtype, unless `type` has one.
AstNodeExpr* Lowering::lowerStringLiteral(FileLine* flp, const Expr& expr, const VType& type) {
    const std::string& text = expr.spelling;
    const VType elem = elementType(type, flp);
    VType own = type;
    const int length = static_cast<int>(text.size());
    if (!type.dtp || type.length() != length) {
        own.setBounds(type.indexLeft, type.indexAscending, length);
        own.width = length * type.elemWidth;
        own.dtp = rangeDType(flp, own);
    }
    AstConst* constp = nullptr;
    if (isCharacterArray(type)) {
        constp = makeStringConst(flp, text);
    } else if (elem.kind == VType::ENUM) {
        V3Number num{flp, std::max(own.width, 1), 0u};
        for (int i = 0; i < length; ++i) {
            const int position = elem.indexOf(std::string{"'"} + text[i] + "'");
            UASSERT_OBJ(position >= 0, flp, "Character that is not a value of its type");
            for (int bit = 0; bit < type.elemWidth; ++bit) {
                if ((position >> bit) & 1) {
                    num.setBit((length - 1 - i) * type.elemWidth + bit, '1');
                }
            }
        }
        constp = new AstConst{flp, num};
        constp->dtypep(own.dtp);
    } else {
        const char* const valuesp = elem.kind == VType::BIT ? "01" : "UX01ZWLH-";
        UASSERT_OBJ(text.find_first_not_of(valuesp) == std::string::npos, flp,
                    "Character that is not a value of its type");
        std::string bits = text;
        for (char& ch : bits) {
            if (ch != '-') ch = vhdlLogicBit(ch);
        }
        constp = makeBitsConst(flp, own.dtp, bits);
    }
    m_exprTypes[expr.serial] = LoweredType{constp, own};
    return constp;
}

//! Report a name that stands for nothing here, although it is declared. After an error, that may
//! be because its declaration was reported.
AstNodeExpr* Lowering::unknownName(const Expr& expr) const {
    if (!expr.declp && expr.text == "null") {  // Of an access type, such as a line
        unsupportedError(expr.flp, "value 'null'");
        return nullptr;
    }
    UASSERT_OBJ(expr.declp, expr.flp, "Name without a declaration");
    if (m_foldedLines.count(expr.declp)) {
        unsupportedError(expr.flp, "value of a line in a function that is folded");
    } else if (expr.declp->isObject()) {
        if (!Speculation::errorCount()) {
            unsupportedError(expr.flp, "use of '" + expr.spelling + "' here");
        }
    } else {
        unsupportedError(expr.flp, "value of the name '" + expr.spelling + "'");
    }
    return nullptr;
}

AstNodeExpr* Lowering::lowerName(FileLine* flp, const Expr& expr) {
    if (const InlineBinding* const bindingp = findBinding(expr)) {
        return readKnown(inlineBinding(expr, *bindingp, false));
    }
    if (const Object* const objectp = findObject(expr)) {
        if (objectp->isVariable()) {
            return readKnown(new AstVarRef{flp, objectp->varp, VAccess::READ});
        }
        if (!objectp->isAlias()) return constantOf(flp, *objectp);
        AstNodeExpr* const aliasp = lowerAlias(*objectp, false);
        return aliasp ? readKnown(aliasp) : nullptr;
    }
    double realValue = 0.0;
    if (isRealConst(expr, &realValue)) return makeRealConst(flp, realValue);
    int64_t unit = 0;
    if (unitValue(expr, unit)) return makeTimeConst(flp, unit);
    if (!expr.declp || expr.declp->cls != NameClass::LITERAL) return unknownName(expr);
    // A literal of a standard package
    const std::vector<std::string>& literals = expr.declp->typep->literals;
    const auto position = std::find(literals.begin(), literals.end(), expr.declp->name);
    VType type;
    if (!openType(flp, expr.declp->typep, type)) return unknownName(expr);
    return makeEnumConst(flp, type, position - literals.begin());
}

//! `std.standard.now`, the current time as a count of femtoseconds
AstNodeExpr* Lowering::makeNow(FileLine* flp) {
    auditNote(flp, V3ErrorCode::VHDLUNCHECKED, "The simulation time has no hardware");
    // The time is only known in the module's timeunit, and one second imported into that unit
    // says how long it is, both filled in after this frontend
    AstTimeImport* const secondp
        = new AstTimeImport{flp, new AstConst{flp, AstConst::RealDouble{}, 1.0}};
    secondp->dtypeSetDouble();
    AstNodeExpr* const secondsp = new AstDivD{flp, new AstTimeD{flp, VTimescale{}}, secondp};
    AstNodeExpr* const fsp
        = new AstMulD{flp, secondsp, new AstConst{flp, AstConst::RealDouble{}, 1e15}};
    AstNodeExpr* const countp = new AstRToIRoundS{flp, fsp};
    countp->dtypep(timeType(flp).dtp);
    return countp;
}

AstNodeExpr* Lowering::lowerQualification(FileLine* flp, const Expr& expr) {
    // The mark gives the operand its type, and its bounds unless it leaves them open (IEEE
    // 1076-2008 9.3.5)
    VType target;
    if (!formalType(specOf(expr, flp), target)) {
        unsupportedError(flp, "qualification with type '" + expr.spelling + "'");
        return nullptr;
    }
    limitSize(flp, target);
    AstNodeExpr* valuep = lowerAnyLength(*expr.a, &target);
    if (!valuep) return nullptr;
    if (!target.isConstrained()) {
        target = typeOfLowered(*expr.a, valuep);
    } else if (target.dtp && target.kind != VType::REAL) {
        checkLength(target, *expr.a, valuep, "qualified operand");
        // integerWidth checks a number that gets fewer bits
        if (!target.isInt() || valuep->width() < target.width) {
            valuep = resizeExpr(valuep, target, flp);
        }
    }
    m_exprTypes[expr.serial] = LoweredType{valuep, target};
    return valuep;
}

AstNodeExpr* Lowering::lowerUnary(FileLine* flp, const Expr& expr, const VType* contextp) {
    int64_t value = 0;
    if (negativeLiteral(expr, value)) return makeTimeConst(flp, value);
    // `not` yields its operand's type, so an aggregate operand takes the context's type
    // (IEEE 1076-2008 9.2.2, 9.3.3.1)
    AstNodeExpr* operandp = lowerExpr(*expr.a, expr.text == "not" ? contextp : nullptr);
    if (!operandp) return nullptr;
    VType type = typeOfLowered(*expr.a, operandp);
    if (isFixedType(type)) return lowerFixedUnary(flp, expr, operandp, type);
    const bool reduction = expr.text == "and" || expr.text == "or" || expr.text == "xor"
                           || expr.text == "nand" || expr.text == "nor" || expr.text == "xnor";
    if (reduction) return makeReduction(flp, operandp, expr.text);
    int64_t number = 0;
    if (type.isInt() && staticOperand(*expr.a, operandp, number)) {
        operandp->deleteTree();
        return makeTimeConst(flp, integerSign(expr.text, number, value) ? value : overflowed(flp));
    }
    if (expr.text == "abs" || expr.text == "-") readAsNumber(expr, 0, operandp, type);
    if (expr.text == "abs") {
        // numeric_std defines "abs" for a signed operand (IEEE 1076-2008
        // 16.8.5), which compares and negates in place
        const bool signedVec = type.isVector() && type.isSigned();
        const bool realOperand = type.kind == VType::REAL;
        if (!type.isInt() && !signedVec && !realOperand) {
            unsupportedError(flp, "abs of a non-integer value");
            operandp->deleteTree();
            return nullptr;
        }
        // |x| is x when x is not negative, and -x otherwise
        operandp = forManyReads(operandp);
        AstNodeExpr* ltZerop = nullptr;
        AstNodeExpr* negp = nullptr;
        if (realOperand) {
            AstConst* const zerop = new AstConst{flp, AstConst::RealDouble{}, 0.0};
            zerop->dtypep(operandp->dtypep());
            ltZerop = new AstLtD{flp, operandp->cloneTree(false), zerop};
            negp = new AstNegateD{flp, operandp->cloneTree(false)};
        } else {
            AstNodeExpr* const zerop
                = type.isInt() ? makeNumber(flp, type, 0) : makeVectorConst(flp, type, 0);
            ltZerop = new AstLtS{flp, operandp->cloneTree(false), zerop};
            negp = new AstNegate{flp, operandp->cloneTree(false)};
        }
        ltZerop->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        negp->dtypep(operandp->dtypep());
        AstCond* const resultp = new AstCond{flp, ltZerop, negp, operandp};
        resultp->dtypep(operandp->dtypep());
        return resultp;
    }
    if (expr.text == "??") {
        // Implicit condition: false for metavalues, which the 2-state model has none of
        AstNodeExpr* const oneConstp = operandp->dtypep()->width() == 1
                                           ? bitConst(flp, '1')
                                           : resizeExpr(bitConst(flp, '1'), type, flp);
        clearBits(operandp, 'z');
        AstEqCase* const eqp = new AstEqCase{flp, operandp, oneConstp};
        eqp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        return eqp;
    }
    if (expr.text == "not") {
        clearBits(operandp, 'z');
        AstNot* const notp = new AstNot{flp, operandp};
        notp->dtypep(type.dtp);
        return notp;
    }
    if (expr.text == "+") return operandp;
    if (expr.text == "-") {
        if (type.kind == VType::REAL) {
            AstNegateD* const negp = new AstNegateD{flp, operandp};
            negp->dtypep(type.dtp);
            return negp;
        }
        // numeric_std defines unary minus for signed vectors and integers
        if (!type.isInt() && !(type.isVector() && type.isSigned())) {
            unsupportedError(flp, "unary '-' on a non-signed value");
            operandp->deleteTree();
            return nullptr;
        }
        AstNegate* const negp = new AstNegate{flp, operandp};
        negp->dtypep(type.dtp);
        return negp;
    }
    unsupportedError(flp, "unary operator '" + expr.text + "'");
    operandp->deleteTree();
    return nullptr;
}

//! The logic values of a constant as characters, the leftmost first. The model has one
//! unknown value, so 'U', 'W' and '-' print as 'X'.
std::string logicTextOfConst(const AstConst* constp) {
    const V3Number& num = constp->num();
    std::string text;
    for (int bit = constp->width() - 1; bit >= 0; --bit) {
        text += num.bitIsZ(bit) ? 'Z' : num.bitIsX(bit) ? 'X' : num.bitIs1(bit) ? '1' : '0';
    }
    return text;
}

//! to_string, to_bstring, to_ostring and to_hstring (IEEE 1076-2008 5.3.2.4, 16.4). A vector
//! of known width gives a string of known length, one character per bit or per group of
//! bits. An integer, Boolean or enumeration value has a text whose length depends on the
//! value, so only a static one is supported.
AstNodeExpr* Lowering::lowerToString(FileLine* flp, const Expr& expr, const std::string& name) {
    std::string realText;
    if (staticRealText(expr, realText)) return makeStringConst(flp, realText);
    int64_t unit = 0;
    if (realTextFormat(expr, realText, unit)) return lowerRealText(expr);
    if (expr.args.size() != 1 || !expr.args[0]) {
        unsupportedError(flp,
                         "'" + name + "' with " + std::to_string(expr.args.size()) + " arguments");
        return nullptr;
    }
    AstNodeExpr* argp = lowerExpr(*expr.args[0], nullptr);
    if (!argp) return nullptr;
    const VType type = typeOfLowered(*expr.args[0], argp);
    // The text of a character is the character itself
    if (name == "to_string" && type.isCharacter()) {
        return resizeExpr(argp, stringType(flp, 1), flp);
    }
    const bool bitwise = type.kind == VType::LOGIC || type.kind == VType::BIT
                         || (type.isVector() && type.elemWidth == 1);
    const bool boolean = type.isBoolean();
    if (!bitwise || boolean) {
        // The text of a scalar value is its literal or its decimal digits
        AstConst* constp = name == "to_string" ? foldStatic(argp) : nullptr;
        if (!constp && name == "to_string") return lowerScalarToString(expr, argp);
        if (!constp || !(type.isInt() || type.kind == VType::ENUM || boolean)) {
            argp->deleteTree();
            unsupportedError(flp, "'" + name + "' of a value of this type");
            return nullptr;
        }
        std::string text;
        if (type.isInt()) {
            // A narrow unsigned value has no sign bit; every other integer is signed
            const bool sign = constp->width() >= 32 || type.intLow < 0;
            text = std::to_string(sign ? static_cast<int64_t>(constp->num().toSQuad())
                                       : static_cast<int64_t>(constp->num().toUQuad()))
                   + unitSuffix(type);
        } else if (boolean) {
            text = constp->num().isNeqZero() ? "true" : "false";
        } else {
            const uint32_t pos = constp->num().toUInt();
            text = pos < type.literals.size() ? type.literals[pos] : std::string{};
            // A character literal's text is the character
            if (text.size() == 3 && text.front() == '\'') text = text.substr(1, 1);
        }
        if (constp != argp) constp->deleteTree();
        argp->deleteTree();
        return makeStringConst(flp, text);
    }
    if (type.isVector() && type.length() <= 0) {
        argp->deleteTree();
        return makeStringConst(flp, "");
    }
    // Bits per character: a hex digit is four, an octal digit three, anything else one
    const int group = name == "to_hstring" || name == "to_hex_string"     ? 4
                      : name == "to_ostring" || name == "to_octal_string" ? 3
                                                                          : 1;
    const int width = argp->width();
    const int digits = (width + group - 1) / group;
    const int pad = digits * group - width;
    const char* const digitChars = "0123456789ABCDEF";
    if (AstConst* const constp = foldStatic(argp)) {
        std::string bits = logicTextOfConst(constp);
        constp->deleteTree();
        argp->deleteTree();
        const bool extend = type.signing == VSigning::SIGNED || bits.front() == 'Z';
        bits.insert(0, pad, extend ? bits.front() : '0');
        std::string text;
        for (size_t i = 0; i < bits.size(); i += group) {
            const std::string digit = bits.substr(i, group);
            if (digit == std::string(group, 'Z')) {
                text += 'Z';
            } else if (digit.find_first_of("XZ") != std::string::npos) {
                text += 'X';
            } else {
                text += digitChars[std::stoi(digit, nullptr, 2)];
            }
        }
        return makeStringConst(flp, text);
    }
    AstNodeExpr* valuep = argp;
    if (pad > 0) {
        // The value extends to whole digits by its sign for a signed vector, else by zeros
        AstNodeExpr* padp = nullptr;
        if (type.signing == VSigning::SIGNED) {
            padp = new AstReplicate{flp, new AstSel{flp, argp->cloneTree(false), width - 1, 1},
                                    static_cast<uint32_t>(pad)};
            padp->dtypep(findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, pad));
        } else {
            padp = new AstConst{flp, V3Number{flp, pad, 0u}};
            padp->dtypep(findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, pad));
        }
        valuep = new AstConcat{flp, padp, argp};
        valuep->dtypep(
            findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, width + pad));
    }
    AstNodeDType* const groupDtp
        = findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, group);
    AstNodeExpr* resultp = nullptr;
    for (int digit = digits - 1; digit >= 0; --digit) {
        AstNodeExpr* const bitsp = new AstSel{flp, valuep->cloneTree(false), digit * group, group};
        bitsp->dtypep(groupDtp);
        // The character of a digit: a chain of compares against each value, the last one
        // being the remaining value
        const int values = 1 << group;
        AstNodeExpr* charp = makeStringConst(flp, std::string(1, digitChars[values - 1]));
        for (int value = values - 2; value >= 0; --value) {
            V3Number num{flp, group, static_cast<uint32_t>(value)};
            AstConst* const valueConstp = new AstConst{flp, num};
            valueConstp->dtypep(groupDtp);
            AstNodeExpr* const eqp = new AstEq{flp, bitsp->cloneTree(false), valueConstp};
            eqp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
            AstNodeExpr* const condp = new AstCond{
                flp, eqp, makeStringConst(flp, std::string(1, digitChars[value])), charp};
            condp->dtypep(charp->dtypep());
            charp = condp;
        }
        bitsp->deleteTree();
        if (resultp) {
            AstNodeExpr* const joinedp = new AstConcat{flp, resultp, charp};
            joinedp->dtypep(findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED,
                                            resultp->width() + 8));
            resultp = joinedp;
        } else {
            resultp = charp;
        }
    }
    valuep->deleteTree();
    return resultp;
}

//! A call of a function of the design or of a standard package. An operator is UNARY or BINARY.
AstNodeExpr* Lowering::lowerCall(FileLine* flp, const Expr& expr, const VType* contextp) {
    if (!callsStandard(expr)) return lowerFunctionCall(expr);
    const std::string& name = expr.text;
    if (isFixedFunction(expr)) return lowerFixedCall(expr);
    if (standardPackage(expr) == "math_real" && isMathRealFunction(name)) {
        return lowerMathCall(expr);
    }
    if (name == "rising_edge" || name == "falling_edge") return lowerEdgeCall(expr);
    if (name == "endfile") return lowerEndfile(expr);
    if (name == "now") return makeNow(flp);
    if (isIntrinsic(name)) return lowerIntrinsic(expr);
    if (isToStringFunction(name) && !isFixedType(expr.declp->targetp()->formals[0].typep)) {
        AstNodeExpr* const stringp = lowerToString(flp, expr, name);
        // A comparison with a string literal reads the literal as characters
        if (stringp && !m_exprTypes.count(expr.serial)) {
            noteCallType(expr, stringp, stringType(flp, stringp->width() / 8));
        }
        return stringp;
    }
    if (name == "to_integer" || name == "to_unsigned" || name == "to_signed") {
        return lowerIntegerFunction(expr, contextp);
    }
    unsupportedError(flp, "function '" + expr.spelling + "'");
    return nullptr;
}

AstNodeExpr* Lowering::lowerTypeConversion(FileLine* flp, const Expr& expr,
                                           const VType* contextp) {
    const std::string& mark = standardMark(expr.declp);
    if (isConversion(mark)) return lowerConversion(expr, contextp);
    if (mark == "real") return lowerRealConversion(expr);
    // A predefined scalar type mark applied to a value is the identity conversion
    if (mark == "boolean" || mark == "bit" || mark == "std_logic" || mark == "std_ulogic") {
        return lowerExpr(*expr.a, nullptr);
    }
    // A declared type mark applied to a value is a type conversion
    const VType* const targetp = findType(expr.declp);
    if (!targetp) {
        // A string has the bounds of its operand (IEEE 1076-2008 9.3.6)
        AstNodeExpr* const valuep = lowerAnyLength(*expr.a, nullptr);
        if (!valuep) return nullptr;
        const VType type = typeOfValue(*expr.a, valuep);
        if (mark == "string" && isCharacterArray(type)) {
            m_exprTypes[expr.serial] = LoweredType{valuep, type};
            return valuep;
        }
        valuep->deleteTree();
        unsupportedError(flp, "type conversion to '" + expr.spelling + "'");
        return nullptr;
    }
    const VType target = *targetp;  // The table may change
    const bool number = target.kind == VType::REAL || (target.isInt() && target.width == 32);
    AstNodeExpr* valuep = lowerAnyLength(*expr.a, nullptr);
    if (!valuep) return nullptr;
    const VType::Kind valueKind = typeOfDType(valuep->dtypep()).kind;
    if (number && (valueKind == VType::INT || valueKind == VType::REAL)) {
        return convertNumber(flp, valuep, target.kind);
    }
    if (target.dtp) {
        checkLength(target, *expr.a, valuep, "converted operand");
        return resizeExpr(valuep, target, flp);
    }
    // A conversion to an unconstrained array takes its bounds from the
    // operand. Closely related arrays have the same packed form, so the
    // operand is the result; anything else has no representable size.
    const VType valueType = typeOfDType(valuep->dtypep());
    const VType targetElem = elementType(target, flp);
    const VType valueElem = elementType(valueType, flp);
    const bool sameType = target.basep && target.basep == valueType.basep;
    const bool sameElement = target.isVector() && valueType.isVector()
                             && target.elemWidth == valueType.elemWidth
                             && targetElem.kind == valueElem.kind;
    if (!sameType && !sameElement) {
        unsupportedError(flp, "conversion to unconstrained type '" + expr.spelling + "'");
        valuep->deleteTree();
        return nullptr;
    }
    if (target.isVector()) {
        VType type = target;
        type.width = valueType.width;
        type.dtp = valuep->dtypep();
        type.takeBounds(typeOfValue(*expr.a, valuep));
        m_exprTypes[expr.serial] = LoweredType{valuep, type};
    }
    return valuep;
}

//! A real element is the bit pattern of its double, so the aggregate stays packed
AstNodeExpr* Lowering::lowerRealElement(const Expr& expr, const VType& type) {
    double realValue = 0.0;
    if (evalReal(expr, realValue)) {
        AstConst* const constp = new AstConst{expr.flp, realBits(expr.flp, realValue)};
        constp->dtypep(findVectorWidth(expr.flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, 64));
        return constp;
    }
    AstNodeExpr* const valuep = lowerExpr(expr, &type);
    return valuep ? new AstRealToBits{expr.flp, valuep} : nullptr;
}

AstNodeExpr* Lowering::lowerOthersAssociation(FileLine* flp, const Expr& expr, const VType& type) {
    if (!type.isConstrained()) {
        // Then this has no bounds (IEEE 1076-2008 9.3.3.3)
        flp->v3error("VHDL: 'others' in an aggregate of an unconstrained type.");
        return nullptr;
    }
    if (type.isNull()) return makeNullArray(flp, type.dtp);
    if (type.kind == VType::RECORD && !type.fields.empty()) {
        // Every element of the record takes the value: a named aggregate of all of them
        Expr named{Expr::AGG_NAMED};
        named.flp = flp;
        named.basep = expr.basep;
        for (const VField& field : type.fields.data()) {
            auto choice = std::make_unique<Expr>(Expr::NAME);
            choice->flp = flp;
            choice->text = field.name;
            choice->spelling = field.name;
            named.choices.emplace_back();
            named.choices.back().push_back(std::move(choice));
            named.args.push_back(cloneExpr(*expr.a));
        }
        return lowerExpr(named, &type);
    }
    // An arbitrary value is replicated across every element
    if (!type.isVector()) {
        unsupportedError(flp, "aggregate value for a non-array type");
        return nullptr;
    }
    if (hasEffects(*expr.a)) {
        Expr elements{Expr::AGG_POSITIONAL};
        elements.flp = flp;
        elements.basep = expr.basep;
        for (int i = 0; i < type.length(); ++i) elements.args.push_back(cloneExpr(*expr.a));
        elements.choices.resize(elements.args.size());
        return lowerExpr(elements, &type);
    }
    VType elemType = elementType(type, flp);
    AstNodeExpr* const valuep = elemType.kind == VType::REAL
                                    ? lowerRealElement(*expr.a, elemType)
                                    : lowerValue(*expr.a, elemType, "aggregate element");
    if (!valuep) return nullptr;
    return repeatValue(flp, valuep, type.length(), type.dtp);
}

//! An external name is a hierarchical reference down the instances of this unit, which
//! the link stage resolves
AstNodeExpr* Lowering::lowerExternalName(const Expr& expr) {
    FileLine* const flp = expr.flp;
    std::vector<const Expr*> steps;
    for (const Expr* stepp = expr.a.get(); stepp; stepp = stepp->a.get()) steps.push_back(stepp);
    std::reverse(steps.begin(), steps.end());
    // An absolute path starts at the root entity, which is this unit when it is the top
    if (expr.intValue < 0 && steps.size() > 1 && steps.front()->text == m_entityName) {
        steps.erase(steps.begin());
    } else if (expr.intValue < 0 || expr.intValue > m_blockDepth) {
        // Each `^` leaves a block, which is part of this module
        unsupportedError(flp, "external name that does not start in this unit");
        return nullptr;
    }
    VType type;
    if (!resolveType(*expr.typeSpec, type)) return nullptr;
    AstNodeExpr* refp = new AstParseRef{flp, steps.front()->text};
    for (std::size_t i = 1; i < steps.size(); ++i) {
        refp = new AstDot{flp, false, refp, new AstParseRef{flp, steps[i]->text}};
    }
    refp->dtypep(type.dtp);
    m_exprTypes[expr.serial] = LoweredType{refp, type};
    return refp;
}

//! The value that a copy of `expr` had in the same statement, null if none is lowered yet
AstNodeExpr* Lowering::sharedValue(const Expr& expr) {
    const auto it = expr.shared ? m_shared.find(expr.source) : m_shared.end();
    if (it == m_shared.end()) return nullptr;
    AstNodeExpr* const valuep = it->second.valuep->cloneTree(false);
    m_exprTypes[expr.serial] = LoweredType{valuep, it->second.type};
    return valuep;
}

//! Keep the value of `expr` for the copies that the statement being lowered has of it
AstNodeExpr* Lowering::shareValue(const Expr& expr, AstNodeExpr* valuep) {
    const VType type = typeOfLowered(expr, valuep);
    if (!VN_IS(valuep, Const)) valuep = holdInTemp(expr.flp, "shared", valuep);
    m_shared[expr.source] = SharedValue{
        {valuep->cloneTree(false), [](AstNodeExpr* nodep) { nodep->deleteTree(); }}, type};
    m_exprTypes[expr.serial] = LoweredType{valuep, type};
    return valuep;
}

//! Lower an expression, for any place that needs a value of static width. A string of varying
//! length is refused here, so that none gets into an object, port or generic with its padding.
AstNodeExpr* Lowering::lowerExpr(const Expr& expr, const VType* contextp) {
    AstNodeExpr* const valuep = lowerAnyLength(expr, contextp);
    VType type;
    if (!valuep || !noted(expr, type) || !type.varies()) return valuep;
    refuseLength(expr.flp, type);
    m_exprTypes[expr.serial] = LoweredType{valuep, type};
    return valuep;
}

//! Lower an expression for a caller that looks at VType::varies of its type
AstNodeExpr* Lowering::lowerAnyLength(const Expr& expr, const VType* contextp) {
    m_exprTypes.erase(expr.serial);
    if (expr.role == Expr::ROLE_UNKNOWN) {
        unsupportedError(expr.flp, "expression whose type depends on something unsupported");
        return nullptr;
    }
    for (AheadValue& ahead : m_ahead) {
        if (!ahead.nodep || ahead.serial != expr.serial) continue;
        AstNodeExpr* const valuep = ahead.nodep;
        ahead.nodep = nullptr;
        m_exprTypes[expr.serial] = LoweredType{valuep, ahead.type};
        return valuep;
    }
    if (AstNodeExpr* const valuep = sharedValue(expr)) return valuep;
    VL_RESTORER(m_order);
    decideOrder(expr);
    AstNodeExpr* resultp = lowerExprKind(expr, contextp);
    if (resultp) {
        resultp = finiteReal(expr, integerWidth(expr, typeValue(expr, resultp)));
        noteSubtype(expr, resultp);
    }
    const AstNodeExpr* const notedp = resultp;
    // The value of a name is that after the calls in its indices, and before any later one
    if (resultp && m_order == Order::FIXED
        && (expr.kind == Expr::NAME || expr.kind == Expr::INDEX || expr.kind == Expr::SLICE
            || expr.kind == Expr::SELECTED)) {
        if (m_materializeLocals) {
            if (resultp->exists(
                    [&](const AstVarRef* refp) { return m_variables.count(refp->varp()); })) {
                resultp = holdInTemp(expr.flp, "read", resultp);
            }
        }
    }
    // Whatever gave a null array, such as a node over its placeholder bit, its value is one
    if (resultp && isNullDType(resultp->dtypep()) && !VN_IS(resultp, Const)) {
        AstNodeExpr* const nullp = makeNullArray(expr.flp, resultp->dtypep());
        resultp->deleteTree();
        resultp = nullp;
    }
    if (resultp && resultp != notedp) {
        const auto it = m_exprTypes.find(expr.serial);
        if (it != m_exprTypes.end()) it->second.nodep = resultp;
    }
    if (resultp && expr.shared && hasToRun(expr)) return shareValue(expr, resultp);
    // Without a value the caller drops its statement, which must not go unnoticed
    if (!resultp && !Speculation::errorCount()) {
        unsupportedError(expr.flp, "expression that the frontend cannot lower");
    }
    return resultp;
}

//! A universal integer, such as the quotient of two times, has 64 bits until its context asks
//! for an integer (IEEE 1076-2008 9.3.6). That has 32, and another value is an error.
AstNodeExpr* Lowering::integerWidth(const Expr& expr, AstNodeExpr* nodep) {
    FileLine* const flp = expr.flp;
    if (!expr.basep || !expr.basep->isInteger() || !typeOfDType(nodep->dtypep()).isInt()) {
        return nodep;
    }
    const VType type = expr.basep->isUniversal() ? timeType(flp) : intType(flp);
    if (nodep->width() == type.width) return nodep;
    if (nodep->width() < type.width) return resizeExpr(nodep, type, flp);
    int64_t value = 0;
    if (staticInteger(nodep, value)) {
        const bool fits = fitsInteger(value);
        if (fits || !mayNotRun()) {
            nodep->deleteTree();
            return makeIntConst(flp, fits ? value : overflowed(flp));
        }
    }
    const auto narrow = [&](AstNodeExpr* widep) {
        // A selection of bits has no sign after the width pass
        AstNodeExpr* const signedp = new AstSigned{flp, resizeExpr(widep, type, flp)};
        signedp->dtypep(type.dtp);
        return signedp;
    };
    if (!m_modp) return narrow(nodep);
    nodep = forManyReads(nodep);
    AstNodeExpr* const testp
        = new AstNeq{flp, resizeExpr(narrow(nodep->cloneTree(false)), timeType(flp), flp),
                     nodep->cloneTree(false)};
    testp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
    return new AstExprStmt{
        flp, makeRuntimeErrorStmt(flp, testp, "VHDL: value that does not fit an integer"),
        narrow(nodep)};
}

//! A known result of an operator or a function on reals. One that is not finite is no value.
AstNodeExpr* Lowering::finiteReal(const Expr& expr, AstNodeExpr* nodep) {
    const bool operation = expr.kind == Expr::BINARY || expr.kind == Expr::UNARY;
    if (!nodep->isDouble() || (!operation && expr.kind != Expr::CALL)) return nodep;
    if (const AstNodeBiop* const biopp = operation ? VN_CAST(nodep, NodeBiop) : nullptr) {
        if (expr.b
            && !(operandMayBeKnown(*expr.a, biopp->lhsp())
                 && operandMayBeKnown(*expr.b, biopp->rhsp()))) {
            return nodep;
        }
    }
    AstConst* const constp = foldStatic(nodep);
    if (!constp) return nodep;
    const bool finite = std::isfinite(constp->num().toDouble());
    if (finite || !mayNotRun()) {
        nodep->deleteTree();
        if (finite) return constp;
        m_designp->lengthErrors.push_back(
            {m_modp, expr.flp, "VHDL: a static operation on reals has no finite result."});
        nodep = makeRealConst(expr.flp, 1.0);
    }
    constp->deleteTree();
    return nodep;
}

AstNodeExpr* Lowering::lowerExprKind(const Expr& expr, const VType* contextp) {
    FileLine* const flp = expr.flp;
    // A lowering of its own expression keeps the inferred types of that expression's nodes
    switch (expr.kind) {
    case Expr::INT_LIT:
        return fitsInteger(expr.intValue) ? makeIntConst(flp, expr.intValue)
                                          : makeTimeConst(flp, expr.intValue);
    case Expr::PHYS_LIT: {
        int64_t scaled = 0;
        if (!physicalValue(expr, scaled)) return nullptr;
        return makeTimeConst(flp, scaled);
    }
    case Expr::REAL_LIT: return makeRealConst(flp, expr.realValue);
    case Expr::UNAFFECTED:
        unsupportedError(flp, "'unaffected' outside an assignment");
        return nullptr;
    case Expr::EXTERNAL: return lowerExternalName(expr);
    case Expr::TRUE_LIT: return bitConst(flp, '1');
    case Expr::FALSE_LIT: return bitConst(flp, '0');
    case Expr::CHAR_LIT:
    case Expr::BITS_LIT:
    case Expr::STRING_LIT:
    case Expr::AGG_POSITIONAL:
    case Expr::AGG_NAMED:
    case Expr::AGG_OTHERS: {
        // The binder knows the type of such a value, and the context may know its bounds
        VType own;
        const VType* const typep = typeInContext(expr, contextp, own);
        if (!typep) {
            unsupportedError(flp, "value of this type");
            return nullptr;
        }
        if (expr.kind == Expr::CHAR_LIT) return lowerCharLiteral(flp, expr, *typep);
        if (expr.kind == Expr::BITS_LIT || expr.kind == Expr::STRING_LIT) {
            return lowerStringLiteral(flp, expr, *typep);
        }
        if (expr.kind == Expr::AGG_OTHERS) {
            AstNodeExpr* const valuep = lowerOthersAssociation(flp, expr, *typep);
            if (valuep) m_exprTypes[expr.serial] = LoweredType{valuep, *typep};
            return valuep;
        }
        VType type = *typep;
        const AheadScope ahead{*this};
        sizeAggregateType(expr, type);
        return lowerAggregate(expr, type);
    }
    case Expr::NAME: return lowerName(flp, expr);
    case Expr::QUAL: return lowerQualification(flp, expr);
    case Expr::ATTR: return lowerAttr(expr);
    case Expr::SELECTED: return lowerSelectedExpr(expr);
    case Expr::PAREN: return lowerAnyLength(*expr.a, contextp);
    case Expr::UNARY: return lowerUnary(flp, expr, contextp);
    case Expr::BINARY: return lowerBinary(expr);
    case Expr::INDEX: return lowerDesignator(expr, false);
    case Expr::CONVERSION: return lowerTypeConversion(flp, expr, contextp);
    case Expr::CALL: {
        const Expr& call = instantiated(expr);
        AstNodeExpr* valuep = call.kind == Expr::CALL ? lowerCall(flp, call, contextp)
                                                      : lowerExprKind(call, contextp);
        if (valuep && &call != &expr) {
            valuep = typeValue(call, valuep);
            noteSubtype(call, valuep);
            const auto it = m_exprTypes.find(call.serial);
            if (it != m_exprTypes.end()) m_exprTypes[expr.serial] = it->second;
        }
        return valuep;
    }
    case Expr::SLICE: return lowerDesignator(expr, false);
    }
    return nullptr;
}

//! Whether the source gives a value with literals alone
static bool isLiteral(const Expr& expr) {
    switch (expr.kind) {
    case Expr::INT_LIT:
    case Expr::REAL_LIT:
    case Expr::BITS_LIT:
    case Expr::STRING_LIT:
    case Expr::CHAR_LIT:
    case Expr::TRUE_LIT:
    case Expr::FALSE_LIT: return true;
    case Expr::NAME: return expr.declp && expr.declp->cls == NameClass::LITERAL;
    case Expr::PAREN:
    case Expr::UNARY:
    case Expr::CONVERSION:
    case Expr::QUAL: return isLiteral(*expr.a);
    case Expr::BINARY: return isLiteral(*expr.a) && isLiteral(*expr.b);
    default: return false;
    }
}

//! The place for a comparison that the source does not have as it is
FileLine* Lowering::quietComparison(FileLine* flp) {
    if (flp->warnIsOff(V3ErrorCode::UNSIGNED) && flp->warnIsOff(V3ErrorCode::CMPCONST)) return flp;
    FileLine* const quietFlp = new FileLine{flp};
    quietFlp->modifyWarnOff(V3ErrorCode::UNSIGNED, true);
    quietFlp->modifyWarnOff(V3ErrorCode::CMPCONST, true);
    return quietFlp;
}

//! The place for an ordering. Verilator reports one that is always true or false, which is only a
//! mistake if it is so wherever the source is used: against a literal. A loop parameter, a
//! generic, a constant or a parameter of a function has another value elsewhere.
FileLine* Lowering::orderingLine(FileLine* flp, const Expr& expr) {
    return isLiteral(*expr.a) || isLiteral(*expr.b) ? flp : quietComparison(flp);
}

//! Lexicographic ordering of two VHDL arrays. Arrays of signed integers flip each
//! element's sign bit, which turns signed element order into unsigned packed order.
AstNodeExpr* Lowering::lowerArrayRelation(FileLine* flp, const std::string& cmpOp, const VType& lt,
                                          const VType& rt, AstNodeExpr*& lp, AstNodeExpr*& rp,
                                          AstNodeDType* bitDtp) {
    const VType* structp = nullptr;
    if (lt.kind == VType::ARRAY && lt.elemp)
        structp = &lt;
    else if (rt.kind == VType::ARRAY && rt.elemp)
        structp = &rt;
    int elemWidth = 1;
    bool elemSigned = false;
    VType elem;
    if (structp) {
        UASSERT_OBJ(lt.kind == VType::ARRAY && rt.kind == VType::ARRAY && lt.elemp && rt.elemp, lp,
                    "Comparison of unrelated array types");
        elemWidth = structp->elemWidth;
        elem = *structp->elemp;
        elemSigned = elem.kind == VType::INT;
    } else {
        elem = elementType(lt, flp);
    }
    UASSERT_OBJ(isDiscrete(elem), lp, "Order of arrays of a type that is not discrete");
    const int lLen = lt.kind == VType::ARRAY ? lt.length() : lt.width;
    const int rLen = rt.kind == VType::ARRAY ? rt.length() : rt.width;
    // A null array has no elements; only its length orders it
    if (lLen <= 0 || rLen <= 0) {
        lp->deleteTree();
        rp->deleteTree();
        bool result = false;
        if (cmpOp == "<" || cmpOp == "<=") {
            result = lLen < rLen || (cmpOp == "<=" && lLen == rLen);
        } else {
            result = lLen > rLen || (cmpOp == ">=" && lLen == rLen);
        }
        return bitConst(flp, result ? '1' : '0');
    }
    // Related array types share their element type, and an array's width is its elements'
    UASSERT_OBJ(lLen * elemWidth == lt.width && rLen * elemWidth == rt.width, lp,
                "Related array operands differ in element width");
    const auto flipSigns = [&](AstNodeExpr* nodep, int elements) -> AstNodeExpr* {
        V3Number maskNum{flp, nodep->width(), 0u};
        for (int i = 0; i < elements; ++i) { maskNum.setBit(i * elemWidth + elemWidth - 1, '1'); }
        AstConst* const maskp = new AstConst{flp, maskNum};
        maskp->dtypep(findVectorWidth(flp, lt.kwd, VSigning::NOSIGN, nodep->width()));
        AstXor* const xorp = new AstXor{flp, nodep, maskp};
        xorp->dtypep(findVectorWidth(flp, lt.kwd, VSigning::NOSIGN, nodep->width()));
        return xorp;
    };
    if (elemSigned) {
        lp = flipSigns(lp, lLen);
        rp = flipSigns(rp, rLen);
    }
    if (lLen == rLen) {
        AstNodeExpr* cmpp = nullptr;
        if (cmpOp == "<") {
            cmpp = new AstLt{flp, lp, rp};
        } else if (cmpOp == "<=") {
            cmpp = new AstLte{flp, lp, rp};
        } else if (cmpOp == ">") {
            cmpp = new AstGt{flp, lp, rp};
        } else {
            cmpp = new AstGte{flp, lp, rp};
        }
        cmpp->dtypep(bitDtp);
        return cmpp;
    }
    const int commonElems = std::min(lLen, rLen);
    const int commonBits = commonElems * elemWidth;
    const VType prefixType = vectorType(flp, lt.kwd, VSigning::NOSIGN, commonBits);
    AstSel* const lpfxp = new AstSel{flp, lp->cloneTree(false), lt.width - commonBits, commonBits};
    lpfxp->dtypep(prefixType.dtp);
    AstSel* const rpfxp = new AstSel{flp, rp->cloneTree(false), rt.width - commonBits, commonBits};
    rpfxp->dtypep(prefixType.dtp);
    lp->deleteTree();
    rp->deleteTree();
    lp = nullptr;
    rp = nullptr;
    AstNodeExpr* const eqp = new AstEqCase{flp, lpfxp->cloneTree(false), rpfxp->cloneTree(false)};
    eqp->dtypep(bitDtp);
    AstNodeExpr* prefixp = nullptr;
    if (cmpOp == "<" || cmpOp == "<=") {
        prefixp = new AstLt{flp, lpfxp, rpfxp};
    } else {
        prefixp = new AstGt{flp, lpfxp, rpfxp};
    }
    prefixp->dtypep(bitDtp);
    // The prefix is equal and the lengths differ; the shorter array is the smaller one
    const bool lengthWins = (cmpOp == "<" || cmpOp == "<=") ? lLen < rLen : lLen > rLen;
    AstNodeExpr* const lengthp = bitConst(flp, lengthWins ? '1' : '0');
    AstAnd* const andp = new AstAnd{flp, eqp, lengthp};
    andp->dtypep(bitDtp);
    AstOr* const resultp = new AstOr{flp, prefixp, andp};
    resultp->dtypep(bitDtp);
    return resultp;
}

AstNodeExpr* Lowering::foldRealRelation(FileLine* flp, const Expr& expr, const std::string& op) {
    // A relational operator whose static operands are reals folds to a bit before
    // either operand is lowered, so a real generic/constant compared to a literal (as in
    // a `when` condition, a generate, or `integer(x) = 8`) becomes a constant. It fires
    // only when at least one operand transitively mentions a real, so ordinary integer
    // or signal comparisons keep their existing path.
    const std::string& rop = op[0] == '?' ? op.substr(1) : op;
    if ((rop == "=" || rop == "/=" || rop == "<" || rop == "<=" || rop == ">" || rop == ">=")
        && (mentionsReal(*expr.a) || mentionsReal(*expr.b))) {
        double lhs = 0.0;
        double rhs = 0.0;
        if (evalReal(*expr.a, lhs) && evalReal(*expr.b, rhs)) {
            bool result = false;
            if (rop == "=") {
                result = lhs == rhs;
            } else if (rop == "/=") {
                result = lhs != rhs;
            } else if (rop == "<") {
                result = lhs < rhs;
            } else if (rop == "<=") {
                result = lhs <= rhs;
            } else if (rop == ">") {
                result = lhs > rhs;
            } else {
                result = lhs >= rhs;
            }
            AstConst* const bitp
                = new AstConst{flp, V3Number{flp, 1, static_cast<uint32_t>(result)}};
            bitp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
            return bitp;
        }
    }
    return nullptr;
}

//! How a function or an operator reads an operand that is an array: as an unsigned or a signed
//! number. The predefined ones do not: they compare and shift elements, also those of an unsigned.
VSigning Lowering::numberSigning(const Declaration& declaration, std::size_t formal) {
    if (declaration.implicit) return VSigning::NOSIGN;
    const std::string& type = declaration.formals[formal].typep->name;
    if (type == "unsigned" || type == "unresolved_unsigned" || type == "unresolved_ufixed") {
        return VSigning::UNSIGNED;
    }
    if (type == "signed" || type == "unresolved_signed" || type == "unresolved_sfixed") {
        return VSigning::SIGNED;
    }
    const std::string& package = declaration.package;
    if (package == "numeric_std_unsigned" || package == "numeric_bit_unsigned"
        || package == "std_logic_unsigned" || declaration.name == "ext") {
        return VSigning::UNSIGNED;
    }
    if (package == "std_logic_signed") {
        return declaration.formals[formal].name == "count" ? VSigning::UNSIGNED : VSigning::SIGNED;
    }
    return declaration.name == "sxt" ? VSigning::SIGNED : VSigning::NOSIGN;
}

//! Whether an operand is one that numberSigning made a number, or a character
static bool isNumber(const VType& type) {
    return type.kind == VType::VECTOR && type.signing != VSigning::NOSIGN;
}

//! Give a lowered operand of a call the signedness that its declaration gives it
void Lowering::readAsNumber(const Expr& call, std::size_t formal, AstNodeExpr*& nodep,
                            VType& type) const {
    const Declaration& declaration = *call.declp->targetp();
    if (type.kind != VType::VECTOR || declaration.formals[formal].typep->kind != TypeDef::ARRAY) {
        return;
    }
    const VSigning signing = numberSigning(declaration, formal);
    if (type.signing == signing) return;
    type.signing = signing;
    type.dtp
        = type.isNull() ? nullArrayDType(call.flp, type.kwd, signing) : rangeDType(call.flp, type);
    nodep = resizeExpr(nodep, type, call.flp);
}

//! Lower the two operands of an operator or of a function
bool Lowering::lowerBinaryOperands(const Expr& expr, BinaryOperands& ops) {
    const bool function = expr.kind == Expr::CALL;
    const Expr& left = function ? *expr.args[0] : *expr.a;
    const Expr& right = function ? *expr.args[1] : *expr.b;
    ops.lp = lowerAnyLength(left, nullptr);
    if (!ops.lp) return false;
    ops.lt = typeOfLowered(left, ops.lp);
    ops.rp = lowerAnyLength(right, nullptr);
    if (!ops.rp) {
        VL_DO_CLEAR(ops.lp->deleteTree(), ops.lp = nullptr);
        return false;
    }
    ops.rt = typeOfLowered(right, ops.rp);
    return true;
}

void Lowering::readAsNumbers(const Expr& call, BinaryOperands& ops) const {
    readAsNumber(call, 0, ops.lp, ops.lt);
    readAsNumber(call, 1, ops.rp, ops.rt);
}

//! Matching equality of two std_logic characters, as the bit it gives: '1', '0' or 'x'
//! (IEEE 1076-2008 9.2.3). The four-state model has one unknown, so 'U', 'X', 'W' and 'Z'
//! all give 'x', and only a literal pair can tell '-' apart from an unknown.
static char matchingEqualityBit(char lhs, char rhs) {
    if (lhs == '-' || rhs == '-') return '1';
    const auto knownBit = [](char value) -> int {
        if (value == '0' || value == 'L') return 0;
        if (value == '1' || value == 'H') return 1;
        return -1;
    };
    const int lhsBit = knownBit(lhs);
    const int rhsBit = knownBit(rhs);
    if (lhsBit < 0 || rhsBit < 0) return 'x';
    return lhsBit == rhsBit ? '1' : '0';
}

AstNodeExpr* Lowering::lowerMatchingRelation(FileLine* flp, const Expr& expr,
                                             const std::string& op, BinaryOperands& ops) {
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    VType& lt = ops.lt;
    VType& rt = ops.rt;
    if (expr.a->kind == Expr::CHAR_LIT && expr.b->kind == Expr::CHAR_LIT) {
        // Two literal characters fold on their own text, since their model values have
        // lost the '-' that makes the match succeed
        char bit = matchingEqualityBit(expr.a->charValue, expr.b->charValue);
        if (op == "?/=" && bit != 'x') bit = bit == '1' ? '0' : '1';
        lp->deleteTree();
        rp->deleteTree();
        return bitConst(flp, bit);
    }
    if (lt.isInt() != rt.isInt()) {
        // As with the plain relational operator, an integer matches a vector of the
        // same value by taking on the vector's type.
        const bool lhsInt = lt.isInt();
        const VType& vectorT = lhsInt ? rt : lt;
        AstNodeExpr*& intOperand = lhsInt ? lp : rp;
        int64_t value = 0;
        if (evalInt(lhsInt ? *expr.a : *expr.b, value)) {
            intOperand->deleteTree();
            intOperand = makeVectorConst(flp, vectorT, value);
        } else {
            intOperand = resizeExpr(intOperand, vectorT, flp);
        }
        (lhsInt ? lt : rt) = vectorT;
    }
    if (lt.width != rt.width && !isNumber(lt)) {
        unsupportedError(flp, "operator '" + op + "' on arrays of different lengths");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    AstNodeExpr* const matchp = lowerMatching(
        expr, lp, rp, vectorType(flp, lt.kwd, lt.signing, std::max(lt.width, rt.width)));
    if (!matchp) return nullptr;
    if (op == "?/=") {
        AstNot* const notp = new AstNot{flp, matchp};
        notp->dtypep(matchp->dtypep());
        return notp;
    }
    return matchp;
}

//! A comparison of two values of one width
AstNodeExpr* Lowering::makeComparison(FileLine* flp, const std::string& op, AstNodeExpr* lp,
                                      AstNodeExpr* rp, bool sign) const {
    AstNodeExpr* resultp = nullptr;
    if (op == "=") {
        resultp = new AstEq{flp, lp, rp};
    } else if (op == "/=") {
        resultp = new AstNeq{flp, lp, rp};
    } else if (op == "<") {
        resultp = sign ? static_cast<AstNodeExpr*>(new AstLtS{flp, lp, rp})
                       : static_cast<AstNodeExpr*>(new AstLt{flp, lp, rp});
    } else if (op == "<=") {
        resultp = sign ? static_cast<AstNodeExpr*>(new AstLteS{flp, lp, rp})
                       : static_cast<AstNodeExpr*>(new AstLte{flp, lp, rp});
    } else if (op == ">") {
        resultp = sign ? static_cast<AstNodeExpr*>(new AstGtS{flp, lp, rp})
                       : static_cast<AstNodeExpr*>(new AstGt{flp, lp, rp});
    } else {
        resultp = sign ? static_cast<AstNodeExpr*>(new AstGteS{flp, lp, rp})
                       : static_cast<AstNodeExpr*>(new AstGte{flp, lp, rp});
    }
    resultp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
    return resultp;
}

//! A comparison by value of two vectors that are numbers, or of one and an integer
AstNodeExpr* Lowering::compareNumbers(FileLine* flp, const Expr& expr, const std::string& cmpOp,
                                      BinaryOperands& ops) {
    AstNodeExpr* const apartp = takeMetavalues(flp, ops.lp, ops.rp, true);
    if (ops.lt.isInt() != ops.rt.isInt()) {
        const bool lhsInt = ops.lt.isInt();
        AstNodeExpr*& intp = lhsInt ? ops.lp : ops.rp;
        const VType& vectorT = lhsInt ? ops.rt : ops.lt;
        // The older packages truncate the integer to the length of the vector, where an unsigned
        // has a sign bit more, and so do the matching operators for std_logic
        const std::string& package = standardPackage(expr);
        const bool older = package.compare(0, 10, "std_logic_") == 0;
        const bool truncates
            = older || (expr.text[0] == '?' && package.compare(0, 11, "numeric_std") == 0);
        int64_t value = 0;
        const bool isStatic = evalInt(lhsInt ? *expr.a : *expr.b, value);
        if (truncates || (isStatic && fitsVector(value, vectorT))) {
            const VType to
                = older && !vectorT.isSigned()
                      ? vectorType(flp, vectorT.kwd, VSigning::SIGNED, vectorT.width + 1)
                      : vectorT;
            if (isStatic) {
                intp->deleteTree();
                intp = makeVectorConst(flp, to, value);
            } else {
                intp = resizeExpr(intp, to, flp);
            }
            (lhsInt ? ops.lt : ops.rt) = to;
        }
    }
    // Both as signed numbers if one is, where an unsigned one needs a bit more
    const auto isSigned = [](const AstNodeExpr* nodep) { return nodep->dtypep()->isSigned(); };
    const bool sign = isSigned(ops.lp) || isSigned(ops.rp);
    const auto widthOf
        = [&](const AstNodeExpr* nodep) { return nodep->width() + (sign && !isSigned(nodep)); };
    const VType type = vectorType(flp, ops.lt.isVector() ? ops.lt.kwd : ops.rt.kwd,
                                  sign ? VSigning::SIGNED : VSigning::UNSIGNED,
                                  std::max(widthOf(ops.lp), widthOf(ops.rp)));
    for (AstNodeExpr** const nodepp : {&ops.lp, &ops.rp}) {
        const bool extended = (*nodepp)->width() != type.width;
        *nodepp = resizeExpr(*nodepp, type, flp);
        if (sign && extended) {
            // The width pass only keeps a signed comparison when its operands are signed
            *nodepp = new AstSigned{flp, *nodepp};
            (*nodepp)->dtypep(type.dtp);
        }
    }
    return unlessApart(apartp,
                       makeComparison(orderingLine(flp, expr), cmpOp, ops.lp, ops.rp, sign),
                       cmpOp == "/=");
}

//! Whether two values of one record type have every array element at the same length, so
//! their packed forms have the same layout. Record equality is elementwise and arrays of
//! different lengths are unequal (IEEE 1076-2008 9.2.3), while a packed comparison of
//! different widths would zero-extend the shorter value and call them equal.
static bool recordLengthsMatch(const VType& lt, const VType& rt) {
    if (lt.kind == VType::RECORD || rt.kind == VType::RECORD) {
        if (lt.kind != rt.kind || lt.fields.size() != rt.fields.size()) return false;
        for (size_t i = 0; i < lt.fields.size(); ++i) {
            if (!lt.fields[i].type || !rt.fields[i].type) return false;
            if (!recordLengthsMatch(*lt.fields[i].type, *rt.fields[i].type)) return false;
        }
        return true;
    }
    if (lt.isVector() && rt.isVector()) {
        if (lt.length() != rt.length()) return false;
        // An array of arrays compares its elements, which may themselves be arrays
        if (lt.kind == VType::ARRAY && rt.kind == VType::ARRAY && lt.elemp && rt.elemp) {
            return recordLengthsMatch(*lt.elemp, *rt.elemp);
        }
    }
    return true;
}

static bool hasRealPart(const VType& type) {
    if (type.kind == VType::REAL) return true;
    if (type.elemp) return hasRealPart(*type.elemp);
    const std::vector<VField>& fields = type.fields.data();
    return std::any_of(fields.begin(), fields.end(),
                       [](const VField& field) { return hasRealPart(*field.type); });
}

//! Whether two arrays or records are equal, comparing the real parts as numbers: 0.0 and -0.0
//! have different bits
AstNodeExpr* Lowering::lowerRealPartsEqual(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp,
                                           const VType& type) {
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    AstNodeExpr* resultp = nullptr;
    const auto add = [&](int offset, const VType& part) {
        const auto partOf = [&](AstNodeExpr* fromp) {
            AstSel* const selp = new AstSel{flp, fromp->cloneTree(false), offset, part.width};
            return packedElementValue(flp, selp, part);
        };
        AstNodeExpr* const lhsp = partOf(lp);
        AstNodeExpr* const rhsp = partOf(rp);
        AstNodeExpr* equalp = nullptr;
        if (part.kind == VType::REAL) {
            equalp = new AstEqD{flp, lhsp, rhsp};
        } else if (hasRealPart(part)) {
            equalp = lowerRealPartsEqual(flp, lhsp, rhsp, part);
            lhsp->deleteTree();
            rhsp->deleteTree();
        } else {
            equalp = identical(flp, lhsp, rhsp, false);
        }
        equalp->dtypep(bitDtp);
        resultp = resultp ? new AstAnd{flp, resultp, equalp} : equalp;
        resultp->dtypep(bitDtp);
    };
    for (const VField& field : type.fields.data()) {
        if (field.width) add(field.offset, *field.type);
    }
    for (int offset = 0; type.elemp && offset < type.width; offset += type.elemWidth) {
        add(offset, *type.elemp);
    }
    return resultp;
}

//! Synthesized logic never has a 'Z' to compare with. A simulator may.
void Lowering::warnNeverHighZ(FileLine* flp) {
    flp->v3warn(CMPCONST, "VHDL: 'Z' in a comparison or choice equals no value, as in"
                          " synthesized logic");
}

//! Take the metavalues that elaboration knows out of two values. Returns whether these alone set
//! the values apart, null if there are none. A number with one is equal to nothing in the
//! packages, itself included, nor is it smaller or larger. Another element is equal to the same
//! metavalue, except a 'Z', which nothing in synthesized logic equals.
AstNodeExpr* Lowering::takeMetavalues(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp,
                                      const bool numbers) const {
    if (!passesDontCare(lp) && !passesDontCare(rp)) return nullptr;
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    AstNodeExpr* apartp = nullptr;
    const auto addAny = [&](AstNodeExpr* maskp) {
        AstNodeExpr* const anyp = new AstRedOr{flp, maskp};
        anyp->dtypep(bitDtp);
        apartp = apartp ? new AstOr{flp, apartp, anyp} : anyp;
        apartp->dtypep(bitDtp);
    };
    const auto maskFor = [&](AstNodeExpr* nodep) {  //
        return maskOf(nodep, 'x', m_designp->dontCareps);
    };
    if (!numbers) {
        AstNodeExpr* const differp = new AstXor{flp, maskFor(lp), maskFor(rp)};
        differp->dtypeFrom(lp);
        addAny(differp);
    }
    for (AstNodeExpr* const nodep : {lp, rp}) {
        const bool highZ = astHasZ(nodep);
        if (highZ) warnNeverHighZ(flp);
        if (numbers || highZ) addAny(numbers ? maskFor(nodep) : maskOf(nodep, 'z', {}));
        clearBits(nodep, 'x');
    }
    return apartp;
}

//! A comparison of two values, given what takeMetavalues returned for them
AstNodeExpr* Lowering::unlessApart(AstNodeExpr* apartp, AstNodeExpr* resultp,
                                   const bool negated) const {
    if (!apartp) return resultp;
    FileLine* const flp = resultp->fileline();
    if (AstConst* const constp = foldStatic(apartp)) {
        const bool apart = !constp->num().isEqZero();
        constp->deleteTree();
        apartp->deleteTree();
        if (!apart) return resultp;
        resultp->deleteTree();
        return bitConst(flp, negated ? '1' : '0');
    }
    AstNodeDType* const dtp = resultp->dtypep();
    if (negated) {
        resultp = new AstOr{flp, apartp, resultp};
    } else {
        apartp = new AstNot{flp, apartp};
        apartp->dtypep(dtp);
        resultp = new AstAnd{flp, apartp, resultp};
    }
    resultp->dtypep(dtp);
    return resultp;
}

//! Whether two values of one length have the same elements, or not
AstNodeExpr* Lowering::identical(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp,
                                 const bool negated) const {
    if (passesDontCare(lp) || passesDontCare(rp)) {
        // Elaboration compares what it knows as written
        AstConst* const lconstp = foldStatic(lp);
        AstConst* const rconstp = foldStatic(rp);
        const bool known = lconstp && rconstp;
        const bool same = known && lconstp->num().isCaseEq(rconstp->num());
        if (lconstp) lconstp->deleteTree();
        if (rconstp) rconstp->deleteTree();
        if (known) {
            lp->deleteTree();
            rp->deleteTree();
            return bitConst(flp, same != negated ? '1' : '0');
        }
    }
    AstNodeExpr* const apartp = takeMetavalues(flp, lp, rp, false);
    AstNodeExpr* const resultp = negated ? static_cast<AstNodeExpr*>(new AstNeqCase{flp, lp, rp})
                                         : new AstEqCase{flp, lp, rp};
    resultp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
    return unlessApart(apartp, resultp, negated);
}

AstNodeExpr* Lowering::lowerRelation(FileLine* flp, const Expr& expr, const std::string& cmpOp,
                                     BinaryOperands& ops, AstNodeDType* bitDtp) {
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    VType& lt = ops.lt;
    VType& rt = ops.rt;
    if (lt.isInt() && rt.isInt()) {
        AstNodeExpr* ip = nullptr;
        if (cmpOp == "=") {
            ip = new AstEq{flp, lp, rp};
        } else if (cmpOp == "/=") {
            ip = new AstNeq{flp, lp, rp};
        } else if (cmpOp == "<") {
            ip = new AstLtS{flp, lp, rp};
        } else if (cmpOp == "<=") {
            ip = new AstLteS{flp, lp, rp};
        } else if (cmpOp == ">") {
            ip = new AstGtS{flp, lp, rp};
        } else {
            ip = new AstGteS{flp, lp, rp};
        }
        // Tag the result like every other comparison so an integer test mixed with a
        // vector test in a logical expression sees matching operand types
        ip->dtypep(bitDtp);
        return ip;
    }
    if (isNumber(lt) || isNumber(rt)) return compareNumbers(flp, expr, cmpOp, ops);
    if (cmpOp != "=" && cmpOp != "/=" && (passesDontCare(lp) || passesDontCare(rp))) {
        // The order in the declaration of the type, where 'Z' is more than '1', is not modelled
        unsupportedError(flp, "ordering of a std_logic or std_logic_vector with 'U', 'X', 'W', "
                              "'Z' or '-'");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    // Equality is elementwise, so two records or arrays with elements of different lengths
    // are unequal whatever their packed values (IEEE 1076-2008 9.2.3)
    const bool differ = (lt.kind == VType::RECORD && rt.kind == VType::RECORD)
                            ? !recordLengthsMatch(lt, rt)
                            : lt.kind == VType::ARRAY && rt.kind == VType::ARRAY
                                  && lt.width == rt.width && !sameShape(lt, rt);
    if ((cmpOp == "=" || cmpOp == "/=") && differ) {
        lp->deleteTree();
        rp->deleteTree();
        AstConst* const resultp
            = new AstConst{flp, V3Number{flp, 1, static_cast<uint32_t>(cmpOp == "/=")}};
        resultp->dtypep(bitDtp);
        return resultp;
    }
    if ((cmpOp == "=" || cmpOp == "/=") && lt.width == rt.width && lt.kind == rt.kind
        && hasRealPart(lt)) {
        AstNodeExpr* const equalp = lowerRealPartsEqual(flp, lp, rp, lt);
        lp->deleteTree();
        rp->deleteTree();
        if (cmpOp == "=") return equalp;
        AstNodeExpr* const notp = new AstNot{flp, equalp};
        notp->dtypep(bitDtp);
        return notp;
    }
    // VHDL array equality: different lengths are unequal, equal lengths compare
    // element by element. A packed bitwise identity comparison is the same test.
    if ((cmpOp == "=" || cmpOp == "/=") && lt.isVhdlArray() && rt.isVhdlArray()) {
        if (lt.width == 0 && rt.width == 0) {
            // Two null arrays of the same type are equal (IEEE 1076-2008 9.2.3)
            lp->deleteTree();
            rp->deleteTree();
            AstConst* const resultp
                = new AstConst{flp, V3Number{flp, 1, static_cast<uint32_t>(cmpOp == "=")}};
            resultp->dtypep(bitDtp);
            return resultp;
        }
        if (lt.width != rt.width) {
            lp->deleteTree();
            rp->deleteTree();
            AstConst* const resultp
                = new AstConst{flp, V3Number{flp, 1, static_cast<uint32_t>(cmpOp == "/=")}};
            resultp->dtypep(bitDtp);
            return resultp;
        }
        return identical(flp, lp, rp, cmpOp == "/=");
    }
    // IEEE 1164 defines `=` on std_logic as identity, so 'X' = 'X' is true; a 4-state
    // equality would report false. The same applies element-wise to a logic vector and a
    // record.
    const bool logicCompare
        = (lt.kind == VType::LOGIC && rt.kind == VType::LOGIC) || lt.kind == VType::RECORD
          || rt.kind == VType::RECORD
          || (lt.kind == VType::VECTOR && rt.kind == VType::VECTOR
              && lt.kwd == VBasicDTypeKwd::LOGIC && rt.kwd == VBasicDTypeKwd::LOGIC);
    if ((cmpOp == "=" || cmpOp == "/=") && logicCompare && lt.width == rt.width) {
        return identical(flp, lp, rp, cmpOp == "/=");
    }
    // VHDL array ordering is lexicographic over the elements; a shorter array is
    // smaller when the common prefix is equal (IEEE 1076-2008 9.2.3).
    if ((cmpOp == "<" || cmpOp == "<=" || cmpOp == ">" || cmpOp == ">=") && lt.isVhdlArray()
        && rt.isVhdlArray()) {
        return lowerArrayRelation(orderingLine(flp, expr), cmpOp, lt, rt, lp, rp, bitDtp);
    }
    return makeComparison(orderingLine(flp, expr), cmpOp, lp, rp, lt.isSigned());
}

AstNodeExpr* Lowering::lowerConcat(FileLine* flp, const Expr& expr, BinaryOperands& ops) {
    // The declaration says which operands are elements (IEEE 1076-2008 9.2.5)
    const Declaration& declaration = *expr.declp->targetp();
    VType type;
    if (!openType(flp, expr.basep, type)) {
        unsupportedError(flp, "concatenation of this type");
        ops.lp->deleteTree();
        ops.rp->deleteTree();
        return nullptr;
    }
    for (const bool left : {true, false}) {
        if (declaration.formals[left ? 0 : 1].typep == declaration.typep) continue;
        AstNodeExpr*& valuep = left ? ops.lp : ops.rp;
        VType& element = left ? ops.lt : ops.rt;
        // A real is in an array as the bits of its double
        if (element.kind == VType::REAL) valuep = new AstRealToBits{flp, valuep};
        VType array = type;
        if (type.elemp && element.kind != VType::REAL) {
            array.elemp = std::make_shared<VType>(element);
        }
        array.elemWidth = element.width;
        array.setBounds(type.indexLeft, type.indexAscending, 1);
        array.width = element.width;
        element = array;
        element.dtp = rangeDType(flp, element);
    }
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    const VType& lt = ops.lt;
    const VType& rt = ops.rt;
    if (lt.isNull() && rt.isNull()) {
        // The result is the right operand
        lp->deleteTree();
        m_exprTypes[expr.serial] = LoweredType{rp, rt};
        return rp;
    }
    // Its index range starts at the left bound of the index subtype
    const VType& part = lt.isNull() ? rt : lt;
    type.elemp = part.elemp;
    type.elemWidth = part.elemWidth;
    if (lt.varies() || rt.varies()) {
        AstNodeExpr* const textp = concatTexts(flp, type, ops);
        noteCallType(expr, textp, type);
        return textp;
    }
    type.width = lt.width + rt.width;
    type.setBounds(type.indexLeft, type.indexAscending, type.width / type.elemWidth);
    type.dtp = findVectorWidth(flp, type.kwd, type.signing, type.width);
    AstNodeExpr* resultp = nullptr;
    if (lt.isNull() || rt.isNull()) {
        (lt.isNull() ? lp : rp)->deleteTree();
        resultp = resizeExpr(lt.isNull() ? rp : lp, type, flp);
    } else {
        resultp = new AstConcat{flp, lp, rp};
        resultp->dtypep(type.dtp);
    }
    m_exprTypes[expr.serial] = LoweredType{resultp, type};
    return resultp;
}

AstNodeExpr* Lowering::lowerLogicalBinary(FileLine* flp, const std::string& op,
                                          BinaryOperands& ops) {
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    VType& lt = ops.lt;
    VType& rt = ops.rt;
    // IEEE 1164 and the predefined operators define and/or/xor/... between a vector and
    // a single scalar bit, applying the scalar to every element: replicate it to width.
    if (lt.isVector() != rt.isVector()) {
        const bool lhsVector = lt.isVector();
        AstNodeExpr*& scalarp = lhsVector ? rp : lp;
        VType& scalarType = lhsVector ? rt : lt;
        const VType& vecT = lhsVector ? lt : rt;
        if (scalarType.kind == VType::LOGIC || scalarType.kind == VType::BIT) {
            if (vecT.isNull()) {
                scalarp = resizeExpr(scalarp, vecT, flp);
            } else {
                scalarp = new AstReplicate{flp, scalarp, static_cast<uint32_t>(vecT.width)};
                scalarp->dtypep(vecT.dtp);
            }
            scalarType = vecT;
        }
    }
    if (lt.width != rt.width || lt.kind != rt.kind) {
        unsupportedError(flp, "logical operation on operands of different types");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    // A logical operator never gives a 'Z' (IEEE 1164), so its operands need not keep one
    clearBits(lp, 'z');
    clearBits(rp, 'z');
    AstNodeExpr* resultp = nullptr;
    if (op == "and" || op == "nand") {
        resultp = new AstAnd{flp, lp, rp};
    } else if (op == "or" || op == "nor") {
        resultp = new AstOr{flp, lp, rp};
    } else {
        resultp = new AstXor{flp, lp, rp};
    }
    resultp->dtypep(lt.dtp);
    if (op == "nand" || op == "nor" || op == "xnor") {
        AstNot* const notp = new AstNot{flp, resultp};
        notp->dtypep(lt.dtp);
        return notp;
    }
    return resultp;
}

AstNodeExpr* Lowering::lowerShiftBinary(FileLine* flp, const Expr& expr, const std::string& op,
                                        BinaryOperands& ops) {
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    const VType& lt = ops.lt;
    if (!lt.isVector()) {
        unsupportedError(flp, "shift or rotate of a non-vector value");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    UASSERT_OBJ(ops.rt.isInt(), rp, "Shift count is not an integer");
    if (lt.isNull()) {
        rp->deleteTree();
        return lp;
    }
    if (op == "rol" || op == "ror") return makeRotate(flp, lp, rp, op == "rol");
    // IEEE 1076-2008 9.2.4 gives the predefined shift operators bit and boolean
    // elements; std_logic_1164 (2008) declares the std_logic_vector ones, so a
    // std_logic_vector shifts without a numeric package
    // A negative count is the opposite shift (IEEE 1076-2008 9.2.4)
    const std::string oppositeOp = op == "sll"   ? "srl"
                                   : op == "srl" ? "sll"
                                   : op == "sla" ? "sra"
                                                 : "sla";
    int64_t count = 0;
    if (staticIntFold(expr.b, count)) {
        if (count < 0) {
            rp->deleteTree();
            rp = makeIntConst(flp, -count);
            return makeShift(flp, lp, rp, oppositeOp, lt);
        }
        return makeShift(flp, lp, rp, op, lt);
    }
    // A dynamic count selects its direction: the count itself when it is
    // non-negative, and `0 - count`, which is non-negative, the other way
    AstNodeExpr* const testp = new AstGteS{flp, rp, makeIntConst(flp, 0)};
    testp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
    AstNodeExpr* const negp = new AstSub{flp, makeIntConst(flp, 0), rp->cloneTree(false)};
    negp->dtypep(intType(flp).dtp);
    AstNodeExpr* const forwardp
        = makeShift(flp, lp->cloneTree(false), rp->cloneTree(false), op, lt);
    AstNodeExpr* const backwardp = makeShift(flp, lp, negp, oppositeOp, lt);
    AstCond* const resultp = new AstCond{flp, testp, forwardp, backwardp};
    resultp->dtypep(forwardp->dtypep());
    return resultp;
}

//! The number that a lowered expression of an integer type is, if elaboration knows it
bool Lowering::staticInteger(AstNodeExpr* nodep, int64_t& value) {
    if (const AstConst* const constp = VN_CAST(nodep, Const)) return constValue(*constp, value);
    AstConst* const constp = foldStatic(nodep);
    const bool known = constp && constValue(*constp, value);
    if (constp) constp->deleteTree();
    return known;
}

//! Whether an operand can have a known value. That of an operator is a constant already if it is
//! known, so that a long sum is not searched again at each level.
bool Lowering::operandMayBeKnown(const Expr& expr, const AstNodeExpr* nodep) {
    const Expr* operandp = &expr;
    while (operandp->kind == Expr::PAREN) operandp = operandp->a.get();
    return (operandp->kind != Expr::BINARY && operandp->kind != Expr::UNARY)
           || VN_IS(nodep, Const);
}

bool Lowering::staticOperand(const Expr& expr, AstNodeExpr* nodep, int64_t& value) {
    return operandMayBeKnown(expr, nodep) && staticInteger(nodep, value);
}

//! Report a static integer that does not fit its type. What follows takes the value 1, which any
//! integer type has: the module may not be a part of the design.
int64_t Lowering::overflowed(FileLine* flp) {
    m_designp->lengthErrors.push_back(
        {m_modp, flp, "VHDL: integer overflow in a static expression."});
    return 1;
}

//! The result of an operator on two known integers, which still has to fit its type
AstNodeExpr* Lowering::staticOperation(FileLine* flp, const std::string& op, int64_t lhs,
                                       int64_t rhs, BinaryOperands& ops) {
    ops.lp->deleteTree();
    ops.rp->deleteTree();
    int64_t value = 0;
    return makeTimeConst(flp, integerOperation(op, lhs, rhs, value) ? value : overflowed(flp));
}

AstNodeExpr* Lowering::lowerPowerBinary(FileLine* flp, const Expr& expr, BinaryOperands& ops) {
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    const VType& lt = ops.lt;
    const std::string& op = expr.text;
    // A static exponent unrolls into a chain of multiplications
    int64_t exponent = 0;
    if (!staticIntFold(expr.b, exponent)) {
        if (!lt.isInt() || !ops.rt.isInt()) {
            unsupportedError(flp, "non-static exponent of a non-integer value");
            lp->deleteTree();
            rp->deleteTree();
            return nullptr;
        }
        // An integer base takes no negative exponent (IEEE 1076-2008 9.2.8)
        AstNodeExpr* const testp = new AstLtS{flp, rp->cloneTree(false), makeIntConst(flp, 0)};
        testp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        AstNodeExpr* const powp = new AstPowSS{flp, lp, rp};
        powp->dtypep(lt.dtp);
        if (!m_modp) {
            testp->deleteTree();
            return powp;
        }
        return new AstExprStmt{
            flp, makeRuntimeErrorStmt(flp, testp, "VHDL: negative exponent of an integer"), powp};
    }
    int64_t base = 0;
    if (lt.isInt() && exponent >= 0 && staticOperand(*expr.a, lp, base)) {
        return staticOperation(flp, op, base, exponent, ops);
    }
    if (exponent < 0 || exponent > 64) {
        unsupportedError(flp, "exponent out of range");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    rp->deleteTree();
    if (!lt.isInt()) {
        unsupportedError(flp, "exponentiation of a non-integer value");
        lp->deleteTree();
        return nullptr;
    }
    if (exponent == 0) {
        lp->deleteTree();
        return makeIntConst(flp, 1);
    }
    lp = forManyReads(lp);
    AstNodeExpr* resultp = lp->cloneTree(false);
    for (int64_t i = 1; i < exponent; ++i) {
        AstNodeExpr* const mulp = new AstMul{flp, resultp, lp->cloneTree(false)};
        mulp->dtypep(lt.dtp);
        resultp = mulp;
    }
    lp->deleteTree();
    return resultp;
}

AstNodeExpr* Lowering::lowerIntArithmetic(FileLine* flp, const Expr& expr, const std::string& op,
                                          BinaryOperands& ops) {
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    VType& lt = ops.lt;
    const VType& rt = ops.rt;
    int64_t lhs = 0;
    int64_t rhs = 0;
    const bool divides = op == "/" || op == "mod" || op == "rem";
    const bool rhsKnown = staticOperand(*expr.b, rp, rhs);
    if (rhsKnown && !(divides && rhs == 0) && staticOperand(*expr.a, lp, lhs)) {
        return staticOperation(flp, op, lhs, rhs, ops);
    }
    // IEEE 1076-2008 5.2.3.1: an operation that cannot deliver the correct result is an
    // error, and a zero divisor has no result
    AstNodeExpr* zeroTestp = nullptr;  // True when the divisor is zero
    if (divides) {
        if (rhsKnown && rhs == 0 && !mayNotRun()) {
            flp->v3error("VHDL: division by zero.");
            lp->deleteTree();
            rp->deleteTree();
            return nullptr;
        }
        // A check of a divisor that is known would keep the division from folding
        if (m_modp && !(rhsKnown && rhs)) {
            // A dynamic divisor can reach zero at run time, where the standard
            // requires an error rather than a silent zero. Test the whole value with a
            // reduction so the operand's width and signedness need no constant.
            AstRedOr* const anyBitp = new AstRedOr{flp, rp->cloneTree(false)};
            anyBitp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
            zeroTestp = new AstNot{flp, anyBitp};
            zeroTestp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        }
    }
    AstNodeExpr* resultp = nullptr;
    // A physical value has 64 bits and the integer that it is multiplied with or divided by 32,
    // and the width pass requires equal widths. The result, also a quotient of two physical
    // values, has the width of the operands.
    if (lt.width < rt.width) {
        lt = timeType(flp);
        lp = resizeExpr(lp, lt, flp);
    } else if (rt.width < lt.width) {
        rp = resizeExpr(rp, timeType(flp), flp);
    }
    if (op == "+") {
        resultp = new AstAdd{flp, lp, rp};
    } else if (op == "-") {
        resultp = new AstSub{flp, lp, rp};
    } else if (op == "*") {
        resultp = new AstMul{flp, lp, rp};
    } else if (op == "rem") {
        // rem takes the dividend's sign, which is what the remainder gives
        resultp = makeRem(flp, lp, rp, lt.dtp, true);
    } else if (op == "mod") {
        resultp = makeMod(flp, lp, rp, lt.dtp, true);
    } else {
        resultp = new AstDivS{flp, lp, rp};
    }
    resultp->dtypep(lt.dtp);
    if (!zeroTestp) return resultp;
    // The check is part of the value, so it only runs where the division does: not on the
    // branch of an `if b /= 0` that keeps it away from a zero divisor
    return new AstExprStmt{flp, makeRuntimeErrorStmt(flp, zeroTestp, "VHDL: division by zero"),
                           resultp};
}

//! numeric_std's signed "/" with an integer, divided on operands wider than the result
AstNodeExpr* Lowering::narrowSignedQuotient(FileLine* flp, AstDivS* quotp, bool intOnLeft,
                                            const VType& to) {
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    const int width = to.width;
    AstNodeExpr* const divisorp = quotp->rhsp();
    AstNodeExpr* condp = nullptr;
    AstNodeExpr* thenp = nullptr;
    AstNodeExpr* elsep = nullptr;
    if (intOnLeft) {
        // The most negative value divided by -1 wraps to the vector's most negative value
        AstNodeExpr* const signp
            = new AstSel{flp, quotp->lhsp()->cloneTree(false), quotp->width() - 1, 1};
        signp->dtypep(bitDtp);
        AstNodeExpr* const minusOnep = new AstRedAnd{flp, divisorp->cloneTree(false)};
        minusOnep->dtypep(bitDtp);
        condp = new AstAnd{flp, signp, minusOnep};
        condp->dtypep(bitDtp);
        AstNodeExpr* const powerp = new AstOneHot{flp, quotp->cloneTree(false)};
        powerp->dtypep(bitDtp);
        condp = new AstAnd{flp, condp, powerp};
        condp->dtypep(bitDtp);
        if (width > 1) {
            AstNodeExpr* const lowp = new AstSel{flp, quotp->cloneTree(false), 0, width - 1};
            AstNodeExpr* const anyp = new AstRedOr{flp, lowp};
            anyp->dtypep(bitDtp);
            AstNodeExpr* const nonep = new AstNot{flp, anyp};
            nonep->dtypep(bitDtp);
            condp = new AstAnd{flp, condp, nonep};
            condp->dtypep(bitDtp);
        }
        thenp = makeBitsConst(flp, to.dtp, '1' + std::string(width - 1, '0'));
        elsep = signedNarrow(flp, quotp, to);
    } else {
        // A divisor that needs more bits than the vector has gives zero
        AstNodeExpr* const lowp = new AstSel{flp, divisorp->cloneTree(false), 0, width};
        lowp->dtypep(to.dtp);
        AstNodeExpr* const extendedp = new AstExtendS{flp, lowp, divisorp->width()};
        extendedp->dtypep(divisorp->dtypep());
        condp = new AstEq{flp, divisorp->cloneTree(false), extendedp};
        condp->dtypep(bitDtp);
        thenp = new AstSel{flp, quotp, 0, width};
        thenp->dtypep(to.dtp);
        elsep = makeBitsConst(flp, to.dtp, std::string(width, '0'));
    }
    AstNodeExpr* resultp = new AstCond{flp, condp, thenp, elsep};
    resultp->dtypep(to.dtp);
    resultp = new AstSigned{flp, resultp};
    resultp->dtypep(to.dtp);
    return resultp;
}

AstNodeExpr* Lowering::lowerVectorArithmetic(FileLine* flp, const Expr& expr,
                                             const std::string& op, BinaryOperands& ops) {
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    VType& lt = ops.lt;
    VType& rt = ops.rt;
    // A static integer operand acts as a natural/signed literal of the vector operand's
    // type; a dynamic one is converted to that type, as numeric_std does
    int intResultWidth = 0;  // Result width when the operands are wider than the result
    const bool intOnLeft = lt.isInt();
    if (lt.isInt() != rt.isInt()) {
        const bool lhsInt = lt.isInt();
        const Expr& intExpr = lhsInt ? *expr.a : *expr.b;
        const VType vectorT = lhsInt ? rt : lt;
        AstNodeExpr*& intOperand = lhsInt ? lp : rp;
        int64_t value = 0;
        const bool isStatic = evalInt(intExpr, value);
        // numeric_std divides by the integer's value, unlike + - * which truncate it
        if ((op == "/" || op == "mod" || op == "rem") && vectorT.isVector()
            && !(isStatic && fitsVector(value, vectorT))) {
            VType wide = vectorType(flp, vectorT.kwd, vectorT.signing,
                                    std::max(vectorT.width, intOperand->width()));
            wide.basep = vectorT.basep;
            intResultWidth = vectorT.width;
            intOperand = resizeExpr(intOperand, wide, flp);
            (lhsInt ? lt : rt) = wide;
        } else {
            if (isStatic) {
                intOperand->deleteTree();
                intOperand = makeVectorConst(flp, vectorT, value);
            } else {
                intOperand = resizeExpr(intOperand, vectorT, flp);
            }
            (lhsInt ? lt : rt) = vectorT;
        }
    }
    // A vector plus or minus a single element: the number 0 or 1, as wide as the vector
    if (lt.isVector() != rt.isVector()) {
        VType& bitType = lt.isVector() ? rt : lt;
        AstNodeExpr*& bitp = lt.isVector() ? rp : lp;
        const VType vectorT = lt.isVector() ? lt : rt;
        if (bitType.kind == VType::LOGIC || bitType.kind == VType::BIT) {
            bitp = resizeExpr(
                bitp, vectorType(flp, vectorT.kwd, VSigning::UNSIGNED, vectorT.width), flp);
            bitp->dtypep(vectorT.dtp);
            bitType = vectorT;
        }
    }
    if (!lt.isVector() || !rt.isVector() || lt.kwd != rt.kwd) {
        unsupportedError(flp, "arithmetic on non-numeric operands");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    // std_logic_arith adds, subtracts and multiplies an unsigned and a signed operand as
    // signed, the unsigned one widened by a zero bit so it keeps its value
    if (lt.isSigned() != rt.isSigned() && (op == "+" || op == "-" || op == "*")) {
        const bool leftUnsigned = lt.signing == VSigning::UNSIGNED;
        VType& unsignedType = leftUnsigned ? lt : rt;
        AstNodeExpr*& unsignedp = leftUnsigned ? lp : rp;
        const VType widened
            = vectorType(flp, unsignedType.kwd, VSigning::UNSIGNED, unsignedType.width + 1);
        unsignedp = resizeExpr(unsignedp, widened, flp);
        unsignedType = vectorType(flp, unsignedType.kwd, VSigning::SIGNED, widened.width);
        unsignedp->dtypep(unsignedType.dtp);
        unsignedType.basep = leftUnsigned ? rt.basep : lt.basep;
    }
    if (lt.isSigned() != rt.isSigned()) {
        unsupportedError(flp, "arithmetic between signed and unsigned operands");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    const VSigning signing = lt.signing;
    int resultWidth = 0;
    if (op == "*") {
        resultWidth = lt.width + rt.width;
    } else if (op == "/") {
        resultWidth = lt.width;
    } else if (op == "mod" || op == "rem") {
        resultWidth = rt.width;
    } else {
        resultWidth = std::max(lt.width, rt.width);
    }
    // numeric_std returns a null array when either operand is one (IEEE 1076-2008 16.8.5)
    if (lt.isNull() || rt.isNull()) {
        lp->deleteTree();
        rp->deleteTree();
        return makeNullArray(flp, nullArrayDType(flp, lt.kwd, signing));
    }
    const int opWidth = std::max(resultWidth, std::max(lt.width, rt.width));
    if (intResultWidth) resultWidth = intResultWidth;
    const VType opType = vectorType(flp, lt.kwd, signing, opWidth);
    lp = resizeExpr(lp, opType, flp);
    rp = resizeExpr(rp, opType, flp);
    AstNodeExpr* resultp = nullptr;
    if (op == "+") {
        resultp = new AstAdd{flp, lp, rp};
    } else if (op == "-") {
        resultp = new AstSub{flp, lp, rp};
    } else if (op == "*") {
        resultp = new AstMul{flp, lp, rp};
    } else if (op == "rem") {
        resultp = makeRem(flp, lp, rp, lp->dtypep(), signing == VSigning::SIGNED);
    } else if (op == "mod") {
        resultp = makeMod(flp, lp, rp, lp->dtypep(), signing == VSigning::SIGNED);
    } else {
        resultp = signing == VSigning::SIGNED ? static_cast<AstNodeExpr*>(new AstDivS{flp, lp, rp})
                                              : static_cast<AstNodeExpr*>(new AstDiv{flp, lp, rp});
    }
    const VType resultType = vectorType(flp, lt.kwd, signing, resultWidth);
    if (resultWidth != opWidth) {
        if (intResultWidth && signing == VSigning::SIGNED && op == "/") {
            return narrowSignedQuotient(flp, VN_AS(resultp, DivS), intOnLeft, resultType);
        }
        // A modulus by an integer can exceed the vector's range
        if (intResultWidth && signing == VSigning::SIGNED && op == "mod" && !intOnLeft) {
            return signedNarrow(flp, resultp, resultType);
        }
        AstSel* const selp = new AstSel{flp, resultp, 0, resultWidth};
        selp->dtypep(resultType.dtp);
        return selp;
    }
    resultp->dtypep(resultType.dtp);
    return resultp;
}

AstNodeExpr* Lowering::lowerRealBinary(FileLine* flp, const std::string& op, BinaryOperands& ops) {
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    if (op == "**" && ops.lt.kind == VType::REAL && ops.rt.isInt()) {
        // IEEE 1076-2008 9.2.8: a real raised to an integer power
        AstNodeExpr* const exponentp = convertNumber(flp, rp, VType::REAL);
        AstPowD* const powp = new AstPowD{flp, lp, exponentp};
        powp->dtypep(findBasic(flp, VBasicDTypeKwd::DOUBLE));
        return powp;
    }
    const bool physical = ops.lt.isPhysical() || ops.rt.isPhysical();
    if (physical && (op == "*" || op == "/")) {
        // T'val(integer(real(T'pos(t)) * r)), IEEE 1076-2008 9.2.7
        AstNodeExpr*& countp = ops.lt.isPhysical() ? lp : rp;
        countp = convertNumber(flp, countp, VType::REAL);
        AstNodeExpr* const realp = op == "*" ? static_cast<AstNodeExpr*>(new AstMulD{flp, lp, rp})
                                             : new AstDivD{flp, lp, rp};
        realp->dtypep(findBasic(flp, VBasicDTypeKwd::DOUBLE));
        return roundNumber(flp, realp, timeType(flp));
    }
    if (op == "*" || op == "/") {
        // The binder only lets universal types mix, IEEE 1076-2008 9.5
        const auto toReal = [&](AstNodeExpr*& nodep, VType& type) {
            if (!type.isInt()) return;
            nodep = convertNumber(flp, nodep, VType::REAL);
            type = realType(flp);
        };
        toReal(lp, ops.lt);
        toReal(rp, ops.rt);
    }
    if (ops.lt.kind != VType::REAL || ops.rt.kind != VType::REAL) {
        unsupportedError(flp, "operator '" + op + "' on a real and a non-real value");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    AstNodeDType* const realDtp = findBasic(flp, VBasicDTypeKwd::DOUBLE);
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    AstNodeExpr* resultp = nullptr;
    if (op == "+") {
        resultp = new AstAddD{flp, lp, rp};
    } else if (op == "-") {
        resultp = new AstSubD{flp, lp, rp};
    } else if (op == "*") {
        resultp = new AstMulD{flp, lp, rp};
    } else if (op == "/") {
        resultp = new AstDivD{flp, lp, rp};
    } else if (op == "mod") {
        // ieee.math_real: x - y * floor(x / y)
        AstNodeExpr* const quotp = new AstDivD{flp, lp->cloneTree(false), rp->cloneTree(false)};
        quotp->dtypep(realDtp);
        AstNodeExpr* const floorp = new AstFloorD{flp, quotp};
        floorp->dtypep(realDtp);
        AstNodeExpr* const mulp = new AstMulD{flp, rp, floorp};
        mulp->dtypep(realDtp);
        resultp = new AstSubD{flp, lp, mulp};
    } else if (op == "=") {
        resultp = new AstEqD{flp, lp, rp};
    } else if (op == "/=") {
        resultp = new AstNeqD{flp, lp, rp};
    } else if (op == "<") {
        resultp = new AstLtD{flp, lp, rp};
    } else if (op == "<=") {
        resultp = new AstLteD{flp, lp, rp};
    } else if (op == ">") {
        resultp = new AstGtD{flp, lp, rp};
    } else if (op == ">=") {
        resultp = new AstGteD{flp, lp, rp};
    } else {
        unsupportedError(flp, "operator '" + op + "' on a real value");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    const bool relational
        = op == "=" || op == "/=" || op == "<" || op == "<=" || op == ">" || op == ">=";
    resultp->dtypep(relational ? bitDtp : realDtp);
    return resultp;
}

//! Whether an index, slice or record element selects from a function call. When the declared
//! type leaves its bounds open, only the value of the call has them.
static bool selectsFromCall(const Expr& expr) {
    const Expr* namep = &expr;
    while (namep->kind == Expr::INDEX || namep->kind == Expr::SLICE
           || namep->kind == Expr::SELECTED) {
        namep = namep->a.get();
    }
    return namep->kind == Expr::CALL;
}

//! Whether running this can stop the simulation or print something
bool canReport(const AstNode* nodesp) {
    for (const AstNode* nodep = nodesp; nodep; nodep = nodep->nextp()) {
        if (nodep->exists([](const AstNode* partp) {
                return VN_IS(partp, Display) || VN_IS(partp, Finish) || VN_IS(partp, Stop);
            })) {
            return true;
        }
    }
    return false;
}

//! A logical operator for bit or boolean. The right operand is only evaluated if
//! the left one does not give the result (IEEE 1076-2008 9.2.2). That makes a difference if it has
//! an effect or reports an error. Any other one is evaluated anyway, as a branch costs more.
AstNodeExpr* Lowering::lowerShortCircuit(const Expr& expr) {
    FileLine* const flp = expr.flp;
    const bool conjunction = expr.text == "and" || expr.text == "nand";
    const bool negated = expr.text[0] == 'n';
    BinaryOperands ops;
    AstNodeExpr*& lhsp = ops.lp;
    AstNodeExpr*& rhsp = ops.rp;
    lhsp = lowerExpr(*expr.a, nullptr);
    if (m_evaluating) lhsp = evalConst(flp, lhsp);
    if (!lhsp) return nullptr;
    if (AstConst* const constp = foldStatic(lhsp)) {
        const bool value = constp->num().isTrue();
        // In a chain of operators the next one asks the same
        VL_DO_DANGLING(lhsp->deleteTree(), lhsp);
        lhsp = constp;
        if (value != conjunction) {
            VL_DO_DANGLING(lhsp->deleteTree(), lhsp);
            noteSkipped(*expr.b);
            return bitConst(flp, value != negated ? '1' : '0');
        }
    }
    AstNodeStmt* const outerPendingp = takePendingStmts();
    {
        const CheckGuard guard{*this, lhsp, conjunction};
        rhsp = lowerExpr(*expr.b, nullptr);
    }
    if (m_evaluating) rhsp = evalConst(flp, rhsp);
    AstNodeStmt* const pendingp = takePendingStmts();
    m_pendingStmtp = outerPendingp;
    const auto drop = [&]() -> AstNodeExpr* {
        lhsp->deleteTree();
        if (rhsp) rhsp->deleteTree();
        if (pendingp) pendingp->deleteTree();
        return nullptr;
    };
    if (!rhsp) return drop();
    ops.lt = typeOfLowered(*expr.a, lhsp);
    ops.rt = typeOfLowered(*expr.b, rhsp);
    const auto inverted = [&](AstNodeExpr* nodep) {
        AstNodeExpr* const notp = new AstNot{flp, nodep};
        notp->dtypep(nodep->dtypep());
        return notp;
    };
    if (hasEffects(*expr.b) || canReport(pendingp)) {
        AstVarRef* const resultp = VN_AS(holdInTemp(flp, expr.text, lhsp), VarRef);
        AstNodeStmt* const assignp
            = newVariableAssign(flp, new AstVarRef{flp, resultp->varp(), VAccess::WRITE}, rhsp);
        AstNodeExpr* const testp = resultp->cloneTree(false);
        addPendingStmt(new AstIf{flp, conjunction ? testp : inverted(testp),
                                 AstNode::addNextNull<AstNodeStmt, AstNodeStmt>(pendingp, assignp),
                                 nullptr});
        return negated ? inverted(resultp) : resultp;
    }
    m_pendingStmtp = AstNode::addNextNull(m_pendingStmtp, pendingp);
    if (canReport(rhsp)) {
        AstNodeDType* const dtp = lhsp->dtypep();
        AstNodeExpr* const resultp
            = conjunction ? static_cast<AstNodeExpr*>(new AstLogAnd{flp, lhsp, rhsp})
                          : new AstLogOr{flp, lhsp, rhsp};
        resultp->dtypep(dtp);
        return negated ? inverted(resultp) : resultp;
    }
    AstNodeExpr* const resultp = lowerLogicalBinary(flp, expr.text, ops);
    return m_evaluating ? evalConst(flp, resultp) : resultp;
}

AstNodeExpr* Lowering::lowerBinary(const Expr& expr) {
    FileLine* const flp = expr.flp;
    const std::string& op = expr.text;
    if (op != "&" && isFixedFunction(expr)) return lowerFixedBinary(expr, *expr.a, *expr.b);
    if (AstNodeExpr* const bitp = foldRealRelation(flp, expr, op)) return bitp;
    const bool logicalOp
        = op == "and" || op == "or" || op == "xor" || op == "nand" || op == "nor" || op == "xnor";
    if (skipsOperand(expr)) return lowerShortCircuit(expr);
    BinaryOperands ops;
    if (!lowerBinaryOperands(expr, ops)) return nullptr;
    if (op == "&") return lowerConcat(flp, expr, ops);
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    VType& lt = ops.lt;
    VType& rt = ops.rt;
    if (lt.kind == VType::REAL || rt.kind == VType::REAL) return lowerRealBinary(flp, op, ops);
    if (logicalOp) return lowerLogicalBinary(flp, op, ops);
    readAsNumbers(expr, ops);
    // Those for elements of type bit compare like the plain operators
    if ((op == "?=" || op == "?/=") && standardPackage(expr).compare(0, 11, "numeric_bit") != 0) {
        return lowerMatchingRelation(flp, expr, op, ops);
    }
    // One of the order compares like the plain operator. It has no result for a '-' (IEEE
    // 1076-2008 9.2.3).
    if (op == "?<" || op == "?<=" || op == "?>" || op == "?>=") {
        if (!orderKnown(*expr.a, ops.lp) || !orderKnown(*expr.b, ops.rp)) {
            lp->deleteTree();
            rp->deleteTree();
            return nullptr;
        }
    }
    const std::string cmpOp = op[0] == '?' ? op.substr(1) : op;
    const bool relational = cmpOp == "=" || cmpOp == "/=" || cmpOp == "<" || cmpOp == "<="
                            || cmpOp == ">" || cmpOp == ">=";
    const auto hasDontCare = [&](const Expr& operand, const AstNodeExpr* nodep) {
        return passesDontCare(nodep)
               && (m_designp->metavalues->of(operand) & Metavalues::DONT_CARE);
    };
    if ((cmpOp == "=" || cmpOp == "/=")
        && ((hasDontCare(*expr.a, lp) && mayBeDontCare(*expr.b, rp))
            || (hasDontCare(*expr.b, rp) && mayBeDontCare(*expr.a, lp)))) {
        unsupportedError(flp, "comparison with '-' of a value that may hold it at run time");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    if (relational) {
        if (lt.varies() || rt.varies()) alignTexts(flp, ops);
        return lowerRelation(flp, expr, cmpOp, ops, findBasic(flp, VBasicDTypeKwd::LOGIC));
    }
    if (op == "sll" || op == "srl" || op == "sla" || op == "sra" || op == "rol" || op == "ror") {
        return lowerShiftBinary(flp, expr, op, ops);
    }
    if (op == "**") return lowerPowerBinary(flp, expr, ops);
    const bool arithmetic
        = op == "+" || op == "-" || op == "*" || op == "/" || op == "mod" || op == "rem";
    if (!arithmetic) {
        unsupportedError(flp, "operator '" + op + "'");
        lp->deleteTree();
        rp->deleteTree();
        return nullptr;
    }
    if (lt.isInt() && rt.isInt()) return lowerIntArithmetic(flp, expr, op, ops);
    return lowerVectorArithmetic(flp, expr, op, ops);
}

//! rising_edge/falling_edge: whether the signal has an event in this run, to the given level
AstNodeExpr* Lowering::lowerEdgeCall(const Expr& expr) {
    FileLine* const flp = expr.flp;
    EventTest test;
    if (!eventTest(*expr.args[0], test)) return nullptr;
    AstNodeDType* const logicp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    AstNodeExpr* levelp = new AstVarRef{flp, test.levelp, VAccess::READ};
    if (expr.text == "falling_edge") {
        levelp = new AstNot{flp, levelp};
        levelp->dtypep(logicp);
    }
    AstNodeExpr* const andp
        = new AstAnd{flp, new AstVarRef{flp, test.eventp, VAccess::READ}, levelp};
    andp->dtypep(logicp);
    return andp;
}

//! The remainder operator, signed or unsigned
AstNodeExpr* Lowering::makeRem(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp, AstNodeDType* dtp,
                               bool sign) {
    AstNodeExpr* const remp = sign ? static_cast<AstNodeExpr*>(new AstModDivS{flp, lp, rp})
                                   : static_cast<AstNodeExpr*>(new AstModDiv{flp, lp, rp});
    remp->dtypep(dtp);
    return remp;
}

//! VHDL mod takes the divisor's sign: the remainder, plus the divisor when that remainder is
//! not zero and its sign differs from the divisor's. The sum of two numbers of opposite signs
//! fits the operand width, which `((a % b) + b) % b` would overflow.
AstNodeExpr* Lowering::makeMod(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp, AstNodeDType* dtp,
                               bool sign) {
    if (!sign) return makeRem(flp, lp, rp, dtp, sign);
    rp = forManyReads(rp);
    AstNodeExpr* const remp = forManyReads(makeRem(flp, lp, rp->cloneTree(false), dtp, sign));
    AstNodeDType* const bitp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    const int msb = dtp->width() - 1;
    AstNodeExpr* const zerop = new AstConst{flp, V3Number{flp, dtp->width(), 0u}};
    zerop->dtypep(dtp);
    AstNodeExpr* const nonzerop = new AstNeq{flp, remp->cloneTree(false), zerop};
    nonzerop->dtypep(bitp);
    AstNodeExpr* const remSignp = new AstSel{flp, remp->cloneTree(false), msb, 1};
    remSignp->dtypep(bitp);
    AstNodeExpr* const divSignp = new AstSel{flp, rp->cloneTree(false), msb, 1};
    divSignp->dtypep(bitp);
    AstNodeExpr* const differp = new AstXor{flp, remSignp, divSignp};
    differp->dtypep(bitp);
    AstNodeExpr* const adjustp = new AstAnd{flp, nonzerop, differp};
    adjustp->dtypep(bitp);
    AstNodeExpr* const plusp = new AstAdd{flp, remp->cloneTree(false), rp};
    plusp->dtypep(dtp);
    AstCond* const resultp = new AstCond{flp, adjustp, plusp, remp};
    resultp->dtypep(dtp);
    return resultp;
}

//! One rotation of a vector: the low `count mod width` bits move to the other end. A
//! negative count is the opposite rotation (IEEE 1076-2008 9.2.4), so the signed
//! remainder is made non-negative before its direction picks the two shifts.
AstNodeExpr* Lowering::makeRotate(FileLine* flp, AstNodeExpr* valuep, AstNodeExpr* amountp,
                                  bool left) {
    AstNodeDType* const dtp = valuep->dtypep();
    const int width = dtp->width();
    const VType intT = intType(flp);
    AstNodeExpr* remp = new AstModDivS{flp, amountp, makeIntConst(flp, width)};
    remp->dtypep(intT.dtp);
    remp = forManyReads(remp);
    // A signed remainder takes the dividend's sign, so a negative one adds the width to
    // become the count of the same direction; -width is a zero rotation either way
    AstNodeExpr* const negativep = new AstLtS{flp, remp->cloneTree(false), makeIntConst(flp, 0)};
    negativep->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
    AstNodeExpr* const wrappedp
        = new AstAdd{flp, remp->cloneTree(false), makeIntConst(flp, width)};
    wrappedp->dtypep(intT.dtp);
    AstNodeExpr* nmodp = new AstCond{flp, negativep, wrappedp, remp};
    nmodp->dtypep(intT.dtp);
    nmodp = forManyReads(nmodp);
    valuep = forManyReads(valuep);
    AstNodeExpr* const restp = new AstSub{flp, makeIntConst(flp, width), nmodp->cloneTree(false)};
    restp->dtypep(intT.dtp);
    AstNodeExpr* const innerp
        = left ? static_cast<AstNodeExpr*>(new AstShiftL{flp, valuep, nmodp, width})
               : static_cast<AstNodeExpr*>(new AstShiftR{flp, valuep, nmodp, width});
    AstNodeExpr* const outerp
        = left ? static_cast<AstNodeExpr*>(
                     new AstShiftR{flp, valuep->cloneTree(false), restp, width})
               : static_cast<AstNodeExpr*>(
                     new AstShiftL{flp, valuep->cloneTree(false), restp, width});
    innerp->dtypep(dtp);
    outerp->dtypep(dtp);
    AstNodeExpr* const resultp = new AstOr{flp, innerp, outerp};
    resultp->dtypep(dtp);
    return resultp;
}

//! The shifted value for one direction, consuming its operands. A predefined
//! `bit_vector` or logic-vector shift fills the vacated positions with the
//! array's edge element: sra with the leftmost, sla with the rightmost (IEEE
//! 1076-2008 9.2.4). A number is only filled with its sign.
AstNodeExpr* Lowering::makeShift(FileLine* flp, AstNodeExpr* valuep, AstNodeExpr* amountp,
                                 const std::string& op, const VType& vt) {
    AstNodeDType* const dtp = valuep->dtypep();
    const int width = dtp->width();
    const bool edgeFill = !isNumber(vt);
    AstNodeExpr* resultp = nullptr;
    if (op == "sll") {
        resultp = new AstShiftL{flp, valuep, amountp, width};
    } else if (op == "sra") {
        if (edgeFill) {
            // VHDL's predefined sra fills with the leftmost element. Shift a signed view so
            // the committed width survives: V3Width turns an AstShiftRS on an unsigned
            // dtype into a logical shift.
            AstNodeDType* const signedDtp
                = findVector(flp, VBasicDTypeKwd::LOGIC, VSigning::SIGNED, width - 1, 0, false);
            AstNodeExpr* const shiftedp
                = new AstShiftRS{flp, new AstCast{flp, valuep, signedDtp}, amountp, width};
            shiftedp->dtypep(signedDtp);
            resultp = new AstCast{flp, shiftedp, dtp};
        } else {
            resultp = vt.isSigned()
                          ? static_cast<AstNodeExpr*>(new AstShiftRS{flp, valuep, amountp, width})
                          : static_cast<AstNodeExpr*>(new AstShiftR{flp, valuep, amountp, width});
        }
    } else if (op == "sla" && edgeFill) {
        // (value << n) | (rightmost_element & ((1 << n) - 1)). The mask subtraction
        // wraps for n >= width, which fills the whole result with the edge element.
        AstConst* const onep = new AstConst{flp, V3Number{flp, width, 1u}};
        onep->dtypep(dtp);
        AstSel* const lsbp = new AstSel{flp, valuep->cloneTree(false), 0, 1};
        lsbp->dtypep(findBasic(flp, VBasicDTypeKwd::BIT));
        AstReplicate* const fillValuep = new AstReplicate{flp, lsbp, static_cast<uint32_t>(width)};
        fillValuep->dtypep(dtp);
        AstNodeExpr* const maskShiftp
            = new AstShiftL{flp, onep->cloneTree(false), amountp->cloneTree(false), width};
        maskShiftp->dtypep(dtp);
        AstNodeExpr* const maskp = new AstSub{flp, maskShiftp, onep};
        maskp->dtypep(dtp);
        AstAnd* const fillp = new AstAnd{flp, fillValuep, maskp};
        fillp->dtypep(dtp);
        AstNodeExpr* const shiftedp = new AstShiftL{flp, valuep, amountp, width};
        shiftedp->dtypep(dtp);
        AstOr* const resultOrp = new AstOr{flp, shiftedp, fillp};
        resultOrp->dtypep(dtp);
        resultp = resultOrp;
    } else if (op == "sla") {
        resultp = new AstShiftL{flp, valuep, amountp, width};
    } else {
        resultp = new AstShiftR{flp, valuep, amountp, width};
    }
    resultp->dtypep(dtp);
    return resultp;
}

//! Standard-package functions that lower to an AST idiom, keyed by folded name
AstNodeExpr* Lowering::makeReduction(FileLine* flp, AstNodeExpr* operandp, const std::string& op) {
    const VType type = typeOfDType(operandp->dtypep());
    AstNodeExpr* resultp = nullptr;
    clearBits(operandp, 'z');
    if (type.isNull()) {
        // The identity of the operator (IEEE 1076-2008 9.2.2)
        operandp->deleteTree();
        resultp = bitConst(flp, op == "and" || op == "nand" ? '1' : '0');
    } else if (op == "and" || op == "nand") {
        resultp = new AstRedAnd{flp, operandp};
    } else if (op == "or" || op == "nor") {
        resultp = new AstRedOr{flp, operandp};
    } else {
        resultp = new AstRedXor{flp, operandp};
    }
    AstNodeDType* const bitDtp = findBasic(
        flp, type.kwd == VBasicDTypeKwd::BIT ? VBasicDTypeKwd::BIT : VBasicDTypeKwd::LOGIC);
    resultp->dtypep(bitDtp);
    if (op == "nand" || op == "nor" || op == "xnor") {
        AstNot* const notp = new AstNot{flp, resultp};
        notp->dtypep(bitDtp);
        return notp;
    }
    return resultp;
}

//! A value whose 'Z' a conversion replaces, by an operation that never gives one
static AstNodeExpr* withoutHighZ(AstNodeExpr* valuep) {
    if (VN_IS(valuep, Const) && !astHasZ(valuep)) return valuep;
    AstConst* const zerop = new AstConst{valuep->fileline(), V3Number{valuep, valuep->width(), 0}};
    zerop->dtypeFrom(valuep);
    AstNodeExpr* const orp = new AstOr{valuep->fileline(), valuep, zerop};
    orp->dtypeFrom(valuep);
    return orp;
}

AstNodeExpr* Lowering::lowerIntrinsic(const Expr& expr) {
    FileLine* const flp = expr.flp;
    const std::string& fn = expr.text;
    const std::vector<ExprP>& argsp = expr.args;
    // The model is 2-state, so no value can be a metavalue
    if (fn == "is_x" || fn == "is_x01" || fn == "is_x01z" || fn == "is_ux01") {
        for (const ExprP& argp : argsp) {
            if (!lowerUnseen(*argp, nullptr)) return nullptr;
        }
        return bitConst(flp, '0');
    }
    // The model is 2-state, so every value is already 0 or 1 and the X01 mapping
    // of the X/Z/don't-care values is the identity
    if (fn == "to_x01" || fn == "to_01" || fn == "to_x01z" || fn == "to_ux01") {
        if (argsp.size() != 1) {
            unsupportedError(flp, "function '" + fn + "' without one argument");
            return nullptr;
        }
        AstNodeExpr* const valuep = lowerExpr(*argsp[0], nullptr);
        return valuep && fn != "to_x01z" ? withoutHighZ(valuep) : valuep;
    }
    if (fn == "std_match") return lowerIntrinsicStdMatch(expr);
    if (argsp.empty()) {
        unsupportedError(flp, "function '" + fn + "' without an argument");
        return nullptr;
    }
    if (fn == "and_reduce" || fn == "or_reduce" || fn == "xor_reduce" || fn == "nand_reduce"
        || fn == "nor_reduce" || fn == "xnor_reduce") {
        if (argsp.size() != 1) {
            unsupportedError(flp, "function '" + fn + "' without one argument");
            return nullptr;
        }
        AstNodeExpr* const operandp = lowerExpr(*argsp[0], nullptr);
        if (!operandp) return nullptr;
        return makeReduction(flp, operandp, fn.substr(0, fn.find("_reduce")));
    }
    if (fn == "resize" || fn == "conv_std_logic_vector" || fn == "conv_unsigned"
        || fn == "conv_signed" || fn == "ext" || fn == "sxt") {
        return lowerIntrinsicResize(expr);
    }
    const bool left = fn == "shift_left" || fn == "shl" || fn == "rotate_left";
    if (left || fn == "shift_right" || fn == "shr" || fn == "rotate_right") {
        BinaryOperands ops;
        if (!lowerBinaryOperands(expr, ops)) return nullptr;
        readAsNumbers(expr, ops);
        if (fn == "rotate_left" || fn == "rotate_right") {
            return makeRotate(flp, ops.lp, ops.rp, left);
        }
        return makeShift(flp, ops.lp, ops.rp, left ? "sll" : "sra", ops.lt);
    }
    if (fn == "minimum" || fn == "maximum") return lowerIntrinsicMinMax(expr, fn, argsp);
    if (fn == "find_leftmost" || fn == "find_rightmost") {
        return lowerIntrinsicFind(flp, fn, argsp);
    }
    if (fn == "conv_integer" || fn == "to_stdulogic" || fn == "to_bit") {
        AstNodeExpr* valuep = lowerExpr(*argsp[0], nullptr);
        if (!valuep) return nullptr;
        if (fn == "to_bit") valuep = withoutHighZ(valuep);
        if (fn == "conv_integer") {
            VType type = typeOfLowered(*argsp[0], valuep);
            readAsNumber(expr, 0, valuep, type);
            return resizeExpr(valuep, intType(flp), flp);
        }
        // A scalar cast keeps the value and only changes the element type
        const VType valueType = typeOfDType(valuep->dtypep());
        const VType target
            = vectorType(flp, fn == "to_bit" ? VBasicDTypeKwd::BIT : VBasicDTypeKwd::LOGIC,
                         VSigning::NOSIGN, valueType.width);
        return resizeExpr(valuep, target, flp);
    }
    // numeric_std_unsigned's To_SLV and To_SULV are aliases of To_StdLogicVector and
    // To_StdULogicVector (IEEE 1076.3)
    if (fn == "to_stdlogicvector" || fn == "to_stdulogicvector" || fn == "to_bitvector"
        || fn == "to_slv" || fn == "to_sulv") {
        const bool toLogic = fn != "to_bitvector";
        // With an array the second argument is what a metavalue becomes
        if (argsp.size() == 2 && expr.declp->targetp()->formals[0].typep->isInteger()) {
            // `to_stdlogicvector(arg, size)`: an integer to a vector of that length
            AstNodeExpr* const valuep = lowerExpr(*argsp[0], nullptr);
            if (!valuep) return nullptr;
            int64_t size = 0;
            if (!resultSize(expr, 1, size)) {
                valuep->deleteTree();
                return nullptr;
            }
            const VType target
                = vectorType(flp, toLogic ? VBasicDTypeKwd::LOGIC : VBasicDTypeKwd::BIT,
                             VSigning::NOSIGN, static_cast<int>(size));
            return resizeExpr(valuep, target, flp);
        }
        AstNodeExpr* valuep = lowerExpr(*argsp[0], nullptr);
        if (!valuep) return nullptr;
        if (!toLogic) valuep = withoutHighZ(valuep);
        const VType valueType = typeOfDType(valuep->dtypep());
        const VType target = vectorType(flp, toLogic ? VBasicDTypeKwd::LOGIC : VBasicDTypeKwd::BIT,
                                        VSigning::NOSIGN, valueType.width);
        return resizeExpr(valuep, target, flp);
    }
    unsupportedError(flp, "function '" + fn + "'");
    return nullptr;
}

//! std_match: '-' in either operand matches anything
AstNodeExpr* Lowering::lowerIntrinsicStdMatch(const Expr& expr) {
    BinaryOperands ops;
    if (!lowerBinaryOperands(expr, ops)) return nullptr;
    const bool fixed = isFixedType(ops.lt);
    const bool known
        = !fixed || (fixedPointKnown(expr.flp, ops.lt) && fixedPointKnown(expr.flp, ops.rt));
    if (!known || ops.lt.width != ops.rt.width || (fixed && !ops.lt.sameBounds(ops.rt))) {
        ops.lp->deleteTree();
        ops.rp->deleteTree();
        return known ? bitConst(expr.flp, '0') : nullptr;
    }
    return lowerMatching(expr, ops.lp, ops.rp, ops.lt);
}

//! The length of the result of a function that a formal gives it, either as a number or as that of
//! an array, which counts for nothing else. Reports one that is not static.
bool Lowering::resultSize(const Expr& call, std::size_t formal, int64_t& size) {
    const ExprP& actual = call.args[formal];
    if (call.declp->targetp()->formals[formal].typep->kind == TypeDef::ARRAY) {
        AstNodeExpr* const valuep = lowerExpr(*actual, nullptr);
        if (!valuep) return false;
        size = typeOfLowered(*actual, valuep).width;
        valuep->deleteTree();
        return true;
    }
    if (staticIntFold(actual, size) && size >= 0 && size <= MAX_TYPE_WIDTH) return true;
    explainNotStatic(actual.get());
    unsupportedError(call.flp, "non-static or invalid width in '" + call.text + "'");
    return false;
}

AstNodeExpr* Lowering::lowerIntrinsicResize(const Expr& expr) {
    FileLine* const flp = expr.flp;
    AstNodeExpr* valuep = lowerExpr(*expr.args[0], nullptr);
    if (!valuep) return nullptr;
    int64_t width = 0;
    if (!resultSize(expr, 1, width)) {
        valuep->deleteTree();
        return nullptr;
    }
    VType type = typeOfLowered(*expr.args[0], valuep);
    readAsNumber(expr, 0, valuep, type);
    const VSigning signing = valuep->dtypep()->isSigned() ? VSigning::SIGNED : VSigning::UNSIGNED;
    const VType target
        = vectorType(flp, type.isVector() ? type.kwd : VBasicDTypeKwd{VBasicDTypeKwd::LOGIC},
                     signing, static_cast<int>(width));
    if (expr.text == "resize" && signing == VSigning::SIGNED && width && width < type.width) {
        checkResize(flp, valuep, target);
        return signedNarrow(flp, valuep, target);
    }
    return resizeExpr(valuep, target, flp);
}

//! The smaller or the larger of two values of one type
AstNodeExpr* Lowering::makeMinMax(FileLine* flp, AstNodeExpr* lhsp, AstNodeExpr* rhsp,
                                  bool maximum) {
    AstNodeDType* const dtp = lhsp->dtypep();
    lhsp = forManyReads(lhsp);
    rhsp = forManyReads(rhsp);
    AstNodeExpr* const smallp = maximum ? rhsp : lhsp;
    AstNodeExpr* const largep = maximum ? lhsp : rhsp;
    AstNodeExpr* const cmpp
        = dtp->isDouble() ? static_cast<AstNodeExpr*>(new AstLtD{flp, smallp, largep})
          : dtp->isSigned()
              ? static_cast<AstNodeExpr*>(new AstLtS{flp, smallp, largep})
              : static_cast<AstNodeExpr*>(new AstLt{quietComparison(flp), smallp, largep});
    cmpp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
    AstCond* const resultp
        = new AstCond{flp, cmpp, lhsp->cloneTree(false), rhsp->cloneTree(false)};
    resultp->dtypep(dtp);
    return resultp;
}

//! The smallest or largest element of an array (IEEE 1076-2008 5.3.2.4)
AstNodeExpr* Lowering::lowerArrayMinMax(const Expr& array, bool maximum) {
    FileLine* const flp = array.flp;
    AstNodeExpr* arrayp = lowerExpr(array, nullptr);
    if (!arrayp) return nullptr;
    const VType type = typeOfLowered(array, arrayp);
    if (!type.isVector()
        || (type.elemp && (type.elemp->isVector() || type.elemp->elemp)
            && !type.elemp->isCharacter())) {
        unsupportedError(flp, "minimum or maximum of a value that is not an array of scalars");
        arrayp->deleteTree();
        return nullptr;
    }
    VType elem = elementType(type, flp);
    if (type.isNull()) {
        // Of no elements, the minimum is the largest value of the element type
        arrayp->deleteTree();
        if (elem.kind == VType::REAL) {
            const double bound = maximum ? std::min(elem.leftValue, elem.rightValue)
                                         : std::max(elem.leftValue, elem.rightValue);
            return makeRealConst(flp, bound);
        }
        indexTypeBounds(elem);
        return makeEnumConst(flp, elem, maximum ? elem.staticLow() : elem.staticHigh());
    }
    if (elem.kind == VType::LOGIC || elem.kind == VType::BIT) {
        AstNodeExpr* const resultp = makeReduction(flp, arrayp, maximum ? "or" : "and");
        resultp->dtypep(elem.dtp);
        return resultp;
    }
    if (m_materializeLocals && !VN_IS(arrayp, Const) && !VN_IS(arrayp, VarRef)) {
        arrayp = holdInTemp(flp, "array", arrayp);
    }
    std::vector<AstNodeExpr*> values;
    for (int i = 0; i < type.length(); ++i) {
        values.push_back(packedElementValue(
            flp, new AstSel{flp, arrayp->cloneTree(false), i * type.elemWidth, type.elemWidth},
            elem));
    }
    arrayp->deleteTree();
    // In pairs, as each value is copied into its comparison
    while (values.size() > 1) {
        std::vector<AstNodeExpr*> winners;
        for (std::size_t i = 0; i + 1 < values.size(); i += 2) {
            AstNodeExpr* winnerp = makeMinMax(flp, values[i], values[i + 1], maximum);
            if (AstConst* const constp = foldStatic(winnerp)) {
                winnerp->deleteTree();
                winnerp = constp;
            }
            winners.push_back(winnerp);
        }
        if (values.size() % 2) winners.push_back(values.back());
        values = std::move(winners);
    }
    return values.front();
}

AstNodeExpr* Lowering::lowerIntrinsicMinMax(const Expr& expr, const std::string& fn,
                                            const std::vector<ExprP>& argsp) {
    FileLine* const flp = expr.flp;
    if (argsp.size() == 1) return lowerArrayMinMax(*argsp[0], fn == "maximum");
    BinaryOperands ops;
    if (!lowerBinaryOperands(expr, ops)) return nullptr;
    readAsNumbers(expr, ops);
    AstNodeExpr*& lp = ops.lp;
    AstNodeExpr*& rp = ops.rp;
    const VType& lt = ops.lt;
    const VType& rt = ops.rt;
    // An integer takes the type of the vector beside it, and a function of numeric_std gives a
    // result as long as the longer of two vectors
    if (isNumber(lt) || isNumber(rt)) {
        const VType& to = lt.isInt() || (rt.isVector() && lt.width < rt.width) ? rt : lt;
        lp = resizeExpr(lp, to, flp);
        rp = resizeExpr(rp, to, flp);
    } else if (lt.varies() || rt.varies()) {
        lp = holdText(lp);
        rp = holdText(rp);
        const VType type = joinedText(flp, lt, rt);
        BinaryOperands copies{lp->cloneTree(false), rp->cloneTree(false), lt, rt};
        alignTexts(flp, copies);
        AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
        AstNodeExpr* const testp
            = lowerArrayRelation(quietComparison(flp), fn == "maximum" ? ">=" : "<", copies.lt,
                                 copies.rt, copies.lp, copies.rp, bitDtp);
        AstCond* const resultp
            = new AstCond{flp, testp, padText(lp, type, flp), padText(rp, type, flp)};
        resultp->dtypep(type.dtp);
        noteCallType(expr, resultp, type);
        return resultp;
    } else if (lt.isVhdlArray()) {
        // The one that "<" says, of the length that it has (IEEE 1076-2008 5.3.2.4)
        AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
        AstNodeExpr* testLp = lp->cloneTree(false);
        AstNodeExpr* testRp = rp->cloneTree(false);
        AstNodeExpr* const testp = lowerArrayRelation(
            quietComparison(flp), fn == "maximum" ? ">=" : "<", lt, rt, testLp, testRp, bitDtp);
        AstConst* const constp = testp ? foldStatic(testp) : nullptr;
        if (constp || !testp || lt.width != rt.width) {
            const bool left = constp && !constp->num().isEqZero();
            if (testp && !constp) {
                unsupportedError(flp, "minimum or maximum of arrays of different lengths");
            }
            if (testp) testp->deleteTree();
            if (constp) constp->deleteTree();
            (left ? rp : lp)->deleteTree();
            if (left || constp) {
                m_exprTypes[expr.serial] = left ? LoweredType{lp, lt} : LoweredType{rp, rt};
                return left ? lp : rp;
            }
            rp->deleteTree();
            return nullptr;
        }
        AstCond* const resultp = new AstCond{flp, testp, lp, rp};
        resultp->dtypep(lt.dtp);
        VType type = lt;
        (void)type.joinBounds(rt);
        m_exprTypes[expr.serial] = LoweredType{resultp, type};
        return resultp;
    }
    return makeMinMax(flp, lp, rp, fn == "maximum");
}

//! find_leftmost and find_rightmost (IEEE 1076-2008 numeric_std): the index of the first
//! element equal to the second argument, scanning from the named end, or -1 if none is
AstNodeExpr* Lowering::lowerIntrinsicFind(FileLine* flp, const std::string& fn,
                                          const std::vector<ExprP>& argsp) {
    if (argsp.size() != 2) {
        unsupportedError(flp, "function '" + fn + "' without two arguments");
        return nullptr;
    }
    AstNodeExpr* const valuep = lowerExpr(*argsp[0], nullptr);
    if (!valuep) return nullptr;
    const VType type = typeOfValue(*argsp[0], valuep);
    AstNodeExpr* const matchp = lowerExpr(*argsp[1], nullptr);
    if (!matchp) {
        valuep->deleteTree();
        return nullptr;
    }
    if (!type.isVector() || type.elemWidth != 1 || !type.hasBounds()) {
        unsupportedError(flp, "function '" + fn + "' of an operand that is not a bit vector");
        valuep->deleteTree();
        matchp->deleteTree();
        return nullptr;
    }
    // The element at bit offset k has index right + k, or right - k for an ascending range.
    // The chain is built from the lowest-priority element out.
    const bool leftmost = fn == "find_leftmost";
    // Without such an element, fixed_pkg gives the index beyond the end instead
    AstNodeExpr* resultp = !isFixedType(type) ? makeIntConst(flp, -1)
                                              : makeIndex(flp, leftmost ? type.right().plus(-1)
                                                                        : type.left().plus(1));
    for (int step = 0; step < type.width; ++step) {
        const int offset = leftmost ? step : type.width - 1 - step;
        AstSel* const selp = new AstSel{flp, valuep->cloneTree(false), offset, 1};
        selp->dtypep(findBasic(flp, type.kwd));
        AstEq* const eqp = new AstEq{flp, selp, matchp->cloneTree(false)};
        eqp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        const VBound index = type.right().plus(type.ascending ? -offset : offset);
        AstCond* const condp = new AstCond{flp, eqp, makeIndex(flp, index), resultp};
        condp->dtypep(resultp->dtypep());
        resultp = condp;
    }
    valuep->deleteTree();
    matchp->deleteTree();
    return resultp;
}

AstNodeExpr* Lowering::lowerRealConversion(const Expr& expr) {
    FileLine* const flp = expr.flp;
    AstNodeExpr* const valuep = lowerExpr(*expr.a, nullptr);
    if (!valuep) return nullptr;
    const VType valueType = typeOfDType(valuep->dtypep());
    if (valueType.kind == VType::REAL) return valuep;
    if (!valueType.isInt()) {
        unsupportedError(flp, "conversion 'real' of a non-integer value");
        valuep->deleteTree();
        return nullptr;
    }
    return convertNumber(flp, valuep, VType::REAL);
}

//! Convert an integer or real value to a numeric type of the given kind
AstNodeExpr* Lowering::convertNumber(FileLine* flp, AstNodeExpr* valuep, VType::Kind kind) {
    const VType::Kind from = typeOfDType(valuep->dtypep()).kind;
    if (from == kind) return valuep;
    if (kind == VType::REAL) {
        // V3Width would correct the sign, but a value that elaboration needs is folded before that
        AstNodeExpr* const realp = valuep->isSigned()
                                       ? static_cast<AstNodeExpr*>(new AstISToRD{flp, valuep})
                                       : new AstIToRD{flp, valuep};
        realp->dtypep(findBasic(flp, VBasicDTypeKwd::DOUBLE));
        return realp;
    }
    return roundNumber(flp, valuep, intType(flp));
}

//! A real rounds to the nearest integer (IEEE 1076-2008 9.3.6); a halfway case may go either way
//! there, and this rounds it away from zero. A known one has 64 bits, see integerWidth.
AstNodeExpr* Lowering::roundNumber(FileLine* flp, AstNodeExpr* realp, const VType& type) {
    if (AstConst* const constp = foldStatic(realp)) {
        int64_t value = 0;
        if (!roundReal(constp->num().toDouble(), value)) value = overflowed(flp);
        constp->deleteTree();
        realp->deleteTree();
        return makeTimeConst(flp, value);
    }
    AstNodeExpr* const roundp = new AstRToIRoundS{flp, realp};
    roundp->dtypep(type.dtp);
    return roundp;
}

//! A call of an ieee.math_real function on doubles. Most map to one double operation. The
//! rest keep the reference body's comparisons, so its halfway cases and zero come out the same.
AstNodeExpr* Lowering::lowerMathCall(const Expr& expr) {
    FileLine* const flp = expr.flp;
    const std::string& fn = expr.text;
    std::vector<AstNodeExpr*> ops;
    const auto discardOperands = [&ops]() {
        for (AstNodeExpr* const opp : ops) opp->deleteTree();
        ops.clear();
    };
    for (const ExprP& argp : expr.args) {
        AstNodeExpr* const opp = lowerExpr(*argp, nullptr);
        if (!opp) {
            discardOperands();
            return nullptr;
        }
        ops.push_back(opp);
    }
    const bool binary
        = ops.size() == 2 && (fn == "arctan" || fn == "log" || fn == "realmax" || fn == "realmin");
    const bool unary = ops.size() == 1 && fn != "realmax" && fn != "realmin";
    if (!binary && !unary) {
        unsupportedError(flp, "math_real '" + fn + "' with " + std::to_string(ops.size())
                                  + " arguments");
        discardOperands();
        return nullptr;
    }
    for (AstNodeExpr* const opp : ops) {
        if (typeOfDType(opp->dtypep()).kind != VType::REAL) {
            unsupportedError(flp, "math_real '" + fn + "' of a non-real argument");
            discardOperands();
            return nullptr;
        }
    }
    AstNodeDType* const realDtp = findBasic(flp, VBasicDTypeKwd::DOUBLE);
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    const auto asReal = [realDtp](AstNodeExpr* const nodep) {
        nodep->dtypep(realDtp);
        return nodep;
    };
    const auto asBit = [bitDtp](AstNodeExpr* const nodep) {
        nodep->dtypep(bitDtp);
        return nodep;
    };
    const auto realConst = [flp, realDtp](double value) {
        AstConst* const constp = new AstConst{flp, AstConst::RealDouble{}, value};
        constp->dtypep(realDtp);
        return constp;
    };
    if (binary) {
        AstNodeExpr* const lhsp = ops[0];
        AstNodeExpr* const rhsp = ops[1];
        if (fn == "arctan") return new AstAtan2D{flp, lhsp, rhsp};
        if (fn == "log") {
            return asReal(new AstDivD{flp, new AstLogD{flp, lhsp}, new AstLogD{flp, rhsp}});
        }
        // The body returns the first operand when it wins the comparison, else the second
        AstNodeExpr* const cmpp
            = fn == "realmax"
                  ? asBit(new AstGteD{flp, lhsp->cloneTree(false), rhsp->cloneTree(false)})
                  : asBit(new AstLteD{flp, lhsp->cloneTree(false), rhsp->cloneTree(false)});
        return asReal(new AstCond{flp, cmpp, lhsp, rhsp});
    }
    AstNodeExpr* const xp = ops[0];
    if (fn == "sqrt") return new AstSqrtD{flp, xp};
    if (fn == "exp") return new AstExpD{flp, xp};
    if (fn == "log") return new AstLogD{flp, xp};
    if (fn == "log10") return new AstLog10D{flp, xp};
    if (fn == "log2") {
        // The body is MATH_LOG2_OF_E * LOG(X)
        return asReal(new AstMulD{flp, realConst(1.4426950408889634074), new AstLogD{flp, xp}});
    }
    if (fn == "sin") return new AstSinD{flp, xp};
    if (fn == "cos") return new AstCosD{flp, xp};
    if (fn == "tan") return new AstTanD{flp, xp};
    if (fn == "arcsin") return new AstAsinD{flp, xp};
    if (fn == "arccos") return new AstAcosD{flp, xp};
    if (fn == "arctan") return new AstAtanD{flp, xp};
    if (fn == "sinh") return new AstSinhD{flp, xp};
    if (fn == "cosh") return new AstCoshD{flp, xp};
    if (fn == "tanh") return new AstTanhD{flp, xp};
    if (fn == "arcsinh") return new AstAsinhD{flp, xp};
    if (fn == "arccosh") return new AstAcoshD{flp, xp};
    if (fn == "arctanh") return new AstAtanhD{flp, xp};
    if (fn == "ceil") return new AstCeilD{flp, xp};
    if (fn == "floor") return new AstFloorD{flp, xp};
    // The body's sign, trunc and round: each compares the operand with zero, the operand
    // being cloned for every use
    const auto isPositive
        = [&]() { return asBit(new AstGtD{flp, xp->cloneTree(false), realConst(0.0)}); };
    const auto isNegative
        = [&]() { return asBit(new AstLtD{flp, xp->cloneTree(false), realConst(0.0)}); };
    AstNodeExpr* resultp = nullptr;
    if (fn == "sign") {
        resultp = asReal(
            new AstCond{flp, isPositive(), realConst(1.0),
                        asReal(new AstCond{flp, isNegative(), realConst(-1.0), realConst(0.0)})});
    } else if (fn == "trunc") {
        resultp = asReal(new AstCond{
            flp, isPositive(), new AstFloorD{flp, xp->cloneTree(false)},
            asReal(new AstCond{flp, isNegative(), new AstCeilD{flp, xp->cloneTree(false)},
                               realConst(0.0)})});
    } else {
        // round: halfway cases away from zero, as floor(x + 0.5) above zero
        resultp = asReal(new AstCond{
            flp, isPositive(),
            new AstFloorD{flp, asReal(new AstAddD{flp, xp->cloneTree(false), realConst(0.5)})},
            asReal(new AstCond{
                flp, isNegative(),
                new AstCeilD{flp, asReal(new AstSubD{flp, xp->cloneTree(false), realConst(0.5)})},
                realConst(0.0)})});
    }
    xp->deleteTree();
    return resultp;
}

//! to_integer, to_unsigned and to_signed of numeric_std and numeric_std_unsigned
AstNodeExpr* Lowering::lowerIntegerFunction(const Expr& expr, const VType* contextp) {
    FileLine* const flp = expr.flp;
    const std::string& name = expr.text;
    if (name == "to_integer") {
        AstNodeExpr* valuep = lowerExpr(*expr.args[0], nullptr);
        if (!valuep) return nullptr;
        VType type = typeOfLowered(*expr.args[0], valuep);
        readAsNumber(expr, 0, valuep, type);
        return resizeExpr(valuep, intType(flp), flp);
    }
    AstNodeExpr* const valuep = lowerExpr(*expr.args[0], nullptr);
    if (!valuep) return nullptr;
    const bool ofArray = expr.declp->targetp()->formals[1].typep->kind == TypeDef::ARRAY;
    int64_t width = 0;
    // A width only the consumer knows takes that width: to_unsigned pads with
    // zeros, and the elements beyond the run-time width are never selected
    if (!ofArray && !staticIntFold(expr.args[1], width) && name == "to_unsigned" && contextp
        && contextp->isVector() && contextp->width > 0) {
        return resizeExpr(valuep, *contextp, flp);
    }
    if (!resultSize(expr, 1, width)) {
        valuep->deleteTree();
        return nullptr;
    }
    const VType target = vectorType(flp, VBasicDTypeKwd::LOGIC,
                                    name == "to_signed" ? VSigning::SIGNED : VSigning::UNSIGNED,
                                    static_cast<int>(width));
    return resizeExpr(valuep, target, flp);
}

//! A conversion to a predefined numeric or vector type
AstNodeExpr* Lowering::lowerConversion(const Expr& expr, const VType* contextp) {
    FileLine* const flp = expr.flp;
    const std::string& name = standardMark(expr.declp);
    const Expr& operand = *expr.a;
    // A nested conversion takes this conversion's context for its run-time width. A
    // function call does not, even one whose return type is unconstrained: the type of a
    // conversion's operand is determined as a complete context, independent of the target
    // type (IEEE 1076-2008 9.3.6, 12.5)
    const bool operandNeedsContext
        = operand.kind == Expr::CONVERSION || (callsStandard(operand) && !operand.args.empty());
    AstNodeExpr* const valuep = lowerExpr(operand, operandNeedsContext ? contextp : nullptr);
    if (!valuep) return nullptr;
    UASSERT_OBJ(valuep->dtypep(), valuep, "VHDL conversion operand has no data type");
    const VType valueType = typeOfDType(valuep->dtypep());
    if (name == "integer" || name == "natural" || name == "positive") {
        if (valueType.isInt()) return valuep;
        if (valueType.kind == VType::REAL) return convertNumber(flp, valuep, VType::INT);
        if (!valueType.isVector() || valueType.width > 32) {
            unsupportedError(flp, name + " of this operand");
            valuep->deleteTree();
            return nullptr;
        }
        return resizeExpr(valuep, intType(flp), flp);
    }
    if (!valueType.isVector()) {
        // A conversion of a value whose width only the consumer knows, e.g. one that
        // holds a run-time-width to_unsigned: the packed form is the same
        if (contextp && contextp->isVector() && contextp->width > 0 && valueType.isInt()) {
            return resizeExpr(valuep, *contextp, flp);
        }
        unsupportedError(flp, "conversion of a non-vector value");
        valuep->deleteTree();
        return nullptr;
    }
    VBasicDTypeKwd kwd = valueType.kwd;
    const VSigning signing = vectorSigning(name);
    if (name == "bit_vector") kwd = VBasicDTypeKwd::BIT;
    if (isNullDType(valuep->dtypep())) {
        valuep->dtypep(nullArrayDType(flp, kwd, signing));
        return valuep;
    }
    const VType target = vectorType(flp, kwd, signing, valueType.width);
    // A change of signedness is marked, since a dtype alone is lost when the width pass
    // gives a variable reference back its own
    return resizeExpr(valuep, target, flp);
}

Lowering::WholeValue::~WholeValue() {
    if (standInp) standInp->deleteTree();
}

//! A reference that stands for the value until it is known which part of it is read
AstNodeExpr* Lowering::WholeValue::standIn(FileLine* flp) {
    standInp = new AstVar{flp, VVarType::MODULETEMP, "__Vwhole", valuep()->dtypep()};
    return new AstVarRef{flp, standInp, VAccess::READ};
}

//! Find where in `whole` a name is that was lowered with a stand-in for that. False if the place
//! is only known at run time, or if this is not a part of it.
bool Lowering::findPart(const AstNodeExpr* nodep, const WholeValue& whole, PartPlace& place) {
    place = PartPlace{};
    place.width = nodep->width();
    if (const AstBitsToRealD* const realp = VN_CAST(nodep, BitsToRealD)) {
        place.real = true;
        nodep = realp->lhsp();
    }
    int64_t lsb = 0;
    while (const AstSel* const selp = VN_CAST(nodep, Sel)) {
        AstConst* const lsbp = foldStatic(selp->lsbp());
        if (!lsbp) return false;
        lsb += lsbp->toSInt();
        lsbp->deleteTree();
        nodep = selp->fromp();
    }
    const AstVarRef* const refp = VN_CAST(nodep, VarRef);
    if (!refp || refp->varp() != whole.standInp) return false;
    if (lsb < 0 || lsb + place.width > whole.valuep()->width()) return false;
    place.lsb = static_cast<int>(lsb);
    return true;
}

//! The value of a name that was lowered with a stand-in for `whole`, now that the calls in its
//! indices have run. Takes the lowered name.
AstNodeExpr* Lowering::readPart(const Expr& name, AstNodeExpr* nodep, const WholeValue& whole) {
    if (!nodep || !whole.standInp) return nodep;
    PartPlace place;
    AstNodeExpr* valuep = nodep;
    if (findPart(nodep, whole, place)) {
        AstConst* const constp
            = new AstConst{name.flp, partOf(*whole.valuep(), place.lsb, place.width)};
        const AstBitsToRealD* const realp = VN_CAST(nodep, BitsToRealD);
        AstNodeDType* const dtp = realp ? realp->lhsp()->dtypep() : nodep->dtypep();
        constp->dtypep(dtp);
        if (!constp->num().isDouble()) constp->num().isSigned(dtp->isSigned());
        valuep = realp ? static_cast<AstNodeExpr*>(new AstBitsToRealD{name.flp, constp}) : constp;
        nodep->deleteTree();
    } else {
        // A node to hold it, as it may be the reference itself
        AstNodeExpr* const holderp = new AstSigned{name.flp, nodep};
        holderp->foreach([&](AstVarRef* refp) {
            if (refp->varp() != whole.standInp) return;
            AstConst* const constp = new AstConst{refp->fileline(), whole.valuep()->num()};
            constp->dtypep(refp->dtypep());
            refp->replaceWith(constp);
            VL_DO_DANGLING(refp->deleteTree(), refp);
        });
        valuep = VN_AS(holderp->op1p()->unlinkFrBack(), NodeExpr);
        holderp->deleteTree();
    }
    const auto it = m_exprTypes.find(name.serial);
    if (it != m_exprTypes.end() && it->second.nodep == nodep) it->second.nodep = valuep;
    return valuep;
}

//! Lower a name that is read or written. A caller that gives `wholep` gets a constant that the
//! name begins with there, and has to find the part itself.
AstNodeExpr* Lowering::lowerDesignator(const Expr& expr, bool write, WholeValue* wholep) {
    FileLine* const flp = expr.flp;
    if (!write && !wholep
        && (expr.kind == Expr::INDEX || expr.kind == Expr::SLICE || expr.kind == Expr::SELECTED)) {
        WholeValue whole;
        return readPart(expr, lowerDesignator(expr, false, &whole), whole);
    }
    VL_RESTORER(m_order);
    decideOrder(expr);
    if (expr.kind == Expr::EXTERNAL) return lowerExternalName(expr);
    if (expr.kind == Expr::NAME) {
        if (const InlineBinding* const bindingp = findBinding(expr)) {
            const AstConst* const constp = VN_CAST(bindingp->nodep(), Const);
            if (wholep && constp) {
                wholep->evalp = bindingp->evalp;
                wholep->boundp = constp;
                return wholep->standIn(flp);
            }
            return inlineBinding(expr, *bindingp, write);
        }
        const Object* const objectp = findObject(expr);
        if (!objectp) return unknownName(expr);
        if (objectp->isAlias()) return lowerAlias(*objectp, write, wholep);
        if (wholep && objectp->valuep) {
            wholep->objectp = objectp->valuep;
            return wholep->standIn(flp);
        }
        if (write && (!objectp->isVariable() || objectp->constant)) {
            flp->v3error("VHDL: cannot assign to constant '" + expr.spelling + "'.");
            return nullptr;
        }
        if (!objectp->isVariable()) return constantOf(flp, *objectp);
        AstVar* const varp = objectp->varp;
        if (write && varp->isInput()) {
            flp->v3error("VHDL: cannot assign to input port '" + expr.spelling + "'.");
            return nullptr;
        }
        return new AstVarRef{flp, varp, write ? VAccess::WRITE : VAccess::READ};
    }
    if (expr.kind == Expr::INDEX || expr.kind == Expr::SLICE) {
        const Expr& prefix = indexedPrefix(expr);
        // A slice of the result of a function, as is x'image(y), is an expression, not a variable
        // designator
        const bool expressionPrefix = prefix.kind == Expr::CALL || prefix.kind == Expr::CONVERSION
                                      || isDrivingValue(prefix)
                                      || (prefix.kind == Expr::ATTR && !prefix.args.empty());
        if (!expressionPrefix && prefix.kind != Expr::NAME && prefix.kind != Expr::INDEX
            && prefix.kind != Expr::SLICE && prefix.kind != Expr::SELECTED) {
            unsupportedError(flp, "selection of a non-name expression");
            return nullptr;
        }
        AstNodeExpr* const basep = expressionPrefix ? lowerAnyLength(prefix, nullptr)
                                                    : lowerDesignator(prefix, write, wholep);
        if (!basep) return nullptr;
        if (!lowerSkippedBounds(*expr.a, prefix)) {
            basep->deleteTree();
            return nullptr;
        }
        const VType type = typeOfLowered(prefix, basep);
        if (prefix.kind == Expr::CALL) noteRange("this value", expr.flp, type);
        if (expr.a.get() != &prefix && checksIndex() && type.isVector() && type.hasBounds()) {
            CheckBounds bounds = boundsOf(flp, type);
            const CheckBounds* const withinp
                = checkSkipped(*expr.a, prefix, type, bounds) ? &bounds : nullptr;
            return lowerSel(expr, basep, type, withinp);
        }
        return lowerSel(expr, basep, type);
    }
    if (expr.kind == Expr::SELECTED) {
        AstNodeExpr* const basep = expr.a->kind == Expr::CALL
                                       ? lowerExpr(*expr.a, nullptr)
                                       : lowerDesignator(*expr.a, write, wholep);
        if (!basep) return nullptr;
        const VType prefixType = typeOfLowered(*expr.a, basep);
        const int position = prefixType.kind == VType::RECORD ? prefixType.indexOf(expr.text) : -1;
        if (position < 0) {
            unsupportedError(flp, "element of this record");
            basep->deleteTree();
            return nullptr;
        }
        const VField& field = prefixType.fields[static_cast<std::size_t>(position)];
        if (!field.type->isConstrained()) {
            unsupportedError(flp, "record element of an unconstrained array type");
            basep->deleteTree();
            return nullptr;
        }
        AstNodeExpr* valuep = nullptr;
        if (field.width) {
            valuep = new AstSel{flp, basep, field.offset, field.width};
            valuep = packedElementValue(flp, VN_AS(valuep, Sel), *field.type);
        } else {
            basep->deleteTree();
            valuep = makeNullArray(flp, field.type->dtp);
        }
        if (field.type->isVector() || field.type->kind == VType::RECORD) {
            m_exprTypes[expr.serial] = LoweredType{valuep, *field.type};
        }
        return valuep;
    }
    unsupportedError(flp, "expression as an assignment target");
    return nullptr;
}

//! Index one array level per argument of `m(i, j)`; a nested `m(i)(j)` arrives here as
//! separate single-argument indexes
AstNodeExpr* Lowering::lowerIndexChain(const Expr& expr, AstNodeExpr* basep, const VType& baseType,
                                       const CheckBounds* withinp) {
    FileLine* const flp = expr.flp;
    // A multi-dimensional index `m(i, j)` descends one array level per argument; a
    // nested `m(i)(j)` yields one single-argument INDEX per level and shares this path
    AstNodeExpr* curp = basep;
    VType levelType = baseType;
    for (size_t ai = 0; ai < expr.args.size(); ++ai) {
        if (!levelType.isVector()) {
            unsupportedError(flp, "index into a non-array value");
            curp->deleteTree();
            return nullptr;
        }
        // A second comma index would descend into a flat vector element. An array of
        // vectors is one-dimensional, so `v(i, j)` has too many indices; the valid form
        // is the chained `v(i)(j)`, which reaches here as separate single-index steps
        UASSERT_OBJ(ai == 0 || levelType.kind != VType::VECTOR, curp,
                    "Too many indexes for an array of vectors");
        VType levelElem;
        if (levelType.kind == VType::ARRAY && levelType.elemp) {
            levelElem = *levelType.elemp;
        } else {
            levelElem.kind = levelType.kwd == VBasicDTypeKwd::BIT ? VType::BIT : VType::LOGIC;
            levelElem.dtp = findBasic(flp, levelType.kwd);
        }
        const int levelWidth = levelType.elemWidth;
        const VType* const typep = levelType.indexp.get();
        VBound relative{0};
        if (!levelType.hasStaticBounds() && indexIn(levelType, *expr.args[ai], relative)) {
            if (withinp || (checksIndex() && !levelType.holds(relative))) {
                const std::unique_ptr<AstNodeExpr, NodeDeleter> indexp{makeIndex(flp, relative)};
                checkIndex(flp, indexp.get(), levelType, withinp);
            }
            withinp = nullptr;
            const int offset = levelType.indexOffset(relative);
            AstSel* const selp = new AstSel{flp, curp, offset * levelWidth, levelWidth};
            curp = packedElementValue(flp, selp, levelElem);
            levelType = levelElem;
            continue;
        }
        // An index is the position of its value in the index type (IEEE 1076-2008 8.4), which for
        // an enumeration value is its encoding
        const VType* const scalarp = typep && typep->kind != VType::ENUM ? typep : nullptr;
        AstNodeExpr* indexp = nullptr;
        int64_t position = 0;
        if (scalarp && !namesObject(*expr.args[ai]) && !hasEffects(*expr.args[ai])
            && indexPosition(*expr.args[ai], scalarp, position)) {
            indexp = makeIntConst(flp, position);
        } else if (scalarp) {
            indexp = lowerExpr(*expr.args[ai], scalarp);
        } else {
            indexp = lowerExpr(*expr.args[ai], nullptr);
        }
        if (!indexp) {
            curp->deleteTree();
            return nullptr;
        }
        VType indexEnum;
        if (!typeOfDType(indexp->dtypep()).isInt()) {
            if (scalarp || enumTypeOfDType(indexp->dtypep(), indexEnum)) {
                indexp = new AstExtend{flp, indexp, 32};
                indexp->dtypep(findBasic(flp, VBasicDTypeKwd::INT));
                if (scalarp && scalarp->kind == VType::LOGIC && !scalarp->isBoolean()) {
                    // The two values of the model are the positions of '0' and '1'
                    indexp = new AstAdd{flp, indexp, makeIntConst(flp, 2)};
                    indexp->dtypep(findBasic(flp, VBasicDTypeKwd::INT));
                }
            } else {
                // A formal an inlined body bound to an enumeration literal has no enum type
                int64_t position = 0;
                if (!evalInt(*expr.args[ai], position)) {
                    unsupportedError(flp, "non-integer index");
                    indexp->deleteTree();
                    curp->deleteTree();
                    return nullptr;
                }
                indexp->deleteTree();
                indexp = makeIntConst(flp, position);
            }
        }
        if (checksIndex() && levelType.hasBounds()) {
            checkIndex(flp, indexp, levelType, withinp);
        }
        withinp = nullptr;
        AstSel* const selp
            = new AstSel{flp, curp, elementOffset(flp, indexp, levelType), levelWidth};
        curp = packedElementValue(flp, selp, levelElem);
        levelType = levelElem;
    }
    if (levelType.isVector() || levelType.kind == VType::RECORD) {
        m_exprTypes[expr.serial] = LoweredType{curp, levelType};
    }
    return curp;
}

//! A slice with a run-time position and a static width, in the base's direction
AstNodeExpr* Lowering::lowerDynamicSlice(const Expr& expr, AstNodeExpr* basep,
                                         const VType& baseType, const CheckBounds* withinp) {
    FileLine* const flp = expr.flp;
    // A dynamic slice position keeps the width static and runs in the base's
    // direction, so the selected elements need no reordering
    const bool ascendingSlice = expr.text != "downto";
    if (ascendingSlice != baseType.ascending) {
        unsupportedError(flp, "slice against the array direction with non-static bounds");
        basep->deleteTree();
        return nullptr;
    }
    VType sliceType;
    if (!dynamicSliceType(expr, baseType, sliceType)) {
        unsupportedError(flp, "non-static slice width");
        basep->deleteTree();
        return nullptr;
    }
    const VType index = intType(flp);
    AstNodeExpr* rightp = lowerUnseen(*expr.b, &index) ? lowerExpr(*expr.c, nullptr) : nullptr;
    if (!rightp) {
        basep->deleteTree();
        return nullptr;
    }
    // The bounds count from the right one. Those of a null slice may differ by more than its
    // length tells.
    const int span = sliceType.length() - 1;
    int64_t left = 0;
    int64_t right = 0;
    if (span >= 0 && !isFixedType(baseType) && !baseType.indexp) {
        if (staticIntFold(expr.c, right)) {
            sliceType.setBounds(ascendingSlice ? right - span : right + span, right,
                                ascendingSlice);
        } else if (staticIntFold(expr.b, left)) {
            sliceType.setBounds(left, ascendingSlice ? left + span : left - span, ascendingSlice);
        } else {
            sliceType.setBounds(ascendingSlice ? -span : span, 0, ascendingSlice,
                                keepOrigin(rightp->cloneTree(false), false));
        }
    }
    if (sliceType.isNull()) {
        rightp->deleteTree();
        basep->deleteTree();
        AstNodeExpr* const nullp = makeNullArray(flp, sliceType.dtp);
        m_exprTypes[expr.serial] = LoweredType{nullp, sliceType};
        return nullp;
    }
    if (checksIndex() && baseType.hasBounds()) {
        checkSliceAt(flp, rightp, sliceType.length(), ascendingSlice, baseType, withinp);
    }
    // The right operand is the selection's least significant element
    AstSel* const selp
        = new AstSel{flp, basep, elementOffset(flp, rightp, baseType), sliceType.width};
    selp->dtypep(sliceType.dtp);
    m_exprTypes[expr.serial] = LoweredType{selp, sliceType};
    return selp;
}

//! Bit offset of the element at a run-time index, from the least significant element
AstNodeExpr* Lowering::elementOffset(FileLine* flp, AstNodeExpr* indexp, const VType& arrayType) {
    AstNodeDType* const intDtp = findBasic(flp, VBasicDTypeKwd::INT);
    AstNodeExpr* offsetp = indexp;
    // The right bound is the least significant element in either direction
    const VBound right = arrayType.right();
    if (arrayType.ascending) {
        offsetp = new AstSub{flp, makeIndex(flp, right), indexp};
    } else if (right.offset() != 0 || right.originp()) {
        offsetp = new AstSub{flp, indexp, makeIndex(flp, right)};
    }
    offsetp->dtypep(intDtp);
    if (arrayType.elemWidth != 1) {
        offsetp = new AstMul{flp, offsetp, makeIntConst(flp, arrayType.elemWidth)};
        offsetp->dtypep(intDtp);
    }
    return offsetp;
}

//! Type of a slice whose bounds are only known at run time. Its length is static, and it has the
//! direction of the array.
bool Lowering::dynamicSliceType(const Expr& slice, const VType& baseType, VType& out) const {
    int64_t count = 0;
    if (!slice.b || !slice.c || !baseType.isVector()
        || !sliceWidth(*slice.b, *slice.c, slice.text != "downto", count)) {
        return false;
    }
    out = baseType;
    out.setLength(count, baseType.ascending, !baseType.hasDirection());
    out.width = out.elemWidth * static_cast<int>(count);
    out.dtp = findVectorWidth(slice.flp, out.kwd, out.signing, out.width);
    return true;
}

//! The prefix that an index or slice of `expr` selects from. The elements of a slice keep
//! their indices, so a slice whose bounds are only known at run time is looked through.
const Expr& Lowering::indexedPrefix(const Expr& expr) const {
    const Expr* prefixp = expr.a.get();
    int64_t bound = 0;
    int64_t bound2 = 0;
    while (prefixp->kind == Expr::SLICE && prefixp->c
           && !staticIndexes(prefixp->b, prefixp->c, bound, bound2)) {
        prefixp = prefixp->a.get();
    }
    return *prefixp;
}

//! Run the calls in the bounds of the slices that indexedPrefix looked through, from the inner one
//! to `outer`. False after an error.
bool Lowering::lowerSkippedBounds(const Expr& outer, const Expr& prefix) {
    if (&outer == &prefix) return true;
    VType type;
    const VType* const indexp = typeOfPrefix(*outer.a, type) ? type.indexp.get() : nullptr;
    return lowerSkippedBounds(*outer.a, prefix) && lowerUnseenBounds(*outer.b, *outer.c, indexp);
}

//! Whether the declarations fix the direction of an object, rather than an actual or the
//! value of a constant. A slice for another direction may then be in a branch that does not
//! run, but is lowered.
bool Lowering::hasOwnDirection(const Expr& object) const {
    if (m_actualDirection || !m_inlineFrames.empty()) return false;
    const Expr* namep = &object;
    while (namep->kind == Expr::INDEX || namep->kind == Expr::SLICE
           || namep->kind == Expr::SELECTED) {
        namep = namep->a.get();
    }
    const Object* const objectp = findObject(*namep);
    return objectp && objectp->isVariable() && !objectp->constant;
}

//! An index or a slice of `basep`. If that is a part of the prefix in the source, which has other
//! bounds, `withinp` are those.
AstNodeExpr* Lowering::lowerSel(const Expr& expr, AstNodeExpr* basep, const VType& baseType,
                                const CheckBounds* withinp) {
    FileLine* const flp = expr.flp;
    if (baseType.kind == VType::LINE && expr.kind == Expr::INDEX) return lineElement(expr, basep);
    if (!baseType.isVector()) {
        unsupportedError(flp, "index or slice of a non-array value");
        basep->deleteTree();
        return nullptr;
    }
    const int elemWidth = baseType.elemWidth;
    if (elemWidth <= 0 && !baseType.isNull()) {
        // An array of unconstrained elements has no element width to select
        unsupportedError(flp, "index of an array with an unconstrained element");
        basep->deleteTree();
        return nullptr;
    }
    if (baseType.varies() && baseType.hasDirection()) {
        // The places after the last character are still in the room for the longest string
        const VType room = baseType.room();
        if (!checksIndex()) return lowerSel(expr, basep, room, withinp);
        basep = holdText(basep);
        CheckBounds bounds = boundsOf(flp, room);
        bounds.rightp.reset(textLength(basep->cloneTree(false), baseType));
        if (const int64_t before = room.left().offset() - 1) {
            AstNodeExpr* const lastp
                = new AstAdd{flp, bounds.rightp.release(), makeIntConst(flp, before)};
            lastp->dtypep(intType(flp).dtp);
            bounds.rightp.reset(lastp);
        }
        return lowerSel(expr, basep, room, &bounds);
    }
    if (!baseType.hasBounds()) {
        unsupportedError(flp, "element or slice of a value whose bounds are not static");
        basep->deleteTree();
        return nullptr;
    }
    if (expr.kind == Expr::INDEX && !isNamedSlice(expr)) {
        return lowerIndexChain(expr, basep, baseType, withinp);
    }
    VType named;  // The range of `v(some_range_t)` or `v(x'range)`
    if (expr.kind == Expr::INDEX && !knownRange(*expr.args[0], named)) {
        // After an error, the declaration that gives the range may be missing
        if (!Speculation::errorCount()) {
            unsupportedError(flp, "slice by a range that is not known here");
        }
        basep->deleteTree();
        return nullptr;
    }
    const bool ascending = expr.kind == Expr::INDEX ? named.ascending : expr.text != "downto";
    if (baseType.ascending != ascending && hasOwnDirection(*expr.a)) {
        flp->v3error("VHDL: slice direction does not match the array (IEEE 1076-2008 8.5).");
        basep->deleteTree();
        return nullptr;
    }
    //! Where the slice is in the array may only be known at run time
    const auto check = [&](const VType& range) {
        VType place = range;
        if (!checksIndex() || !range.hasBounds() || (!withinp && rebaseRange(baseType, place))) {
            return;
        }
        checkSlice(flp, boundsOf(flp, range), baseType, withinp);
    };
    if (expr.kind == Expr::INDEX) {
        check(named);
        return lowerSliceOf(expr, basep, baseType, named);
    }
    VType type = baseType;
    if (!sliceRange(expr, baseType, type)) {
        return lowerDynamicSlice(expr, basep, baseType, withinp);
    }
    check(type);
    if (!lowerUnseenBounds(*expr.b, *expr.c, baseType.indexp.get())) {
        basep->deleteTree();
        return nullptr;
    }
    return lowerSliceOf(expr, basep, baseType, type);
}

//! The slice that `expr` is, by a range whose bounds are known, with its type
AstNodeExpr* Lowering::lowerSliceOf(const Expr& expr, AstNodeExpr* basep, const VType& baseType,
                                    const VType& range) {
    AstNodeExpr* const slicep = sliceOf(expr.flp, basep, baseType, range);
    if (slicep) {
        VType type = baseType;
        type.takeBounds(range);
        type.setArrayWidth();
        type.dtp = slicep->dtypep();
        m_exprTypes[expr.serial] = LoweredType{slicep, type};
    }
    return slicep;
}

//! The bounds of a slice whose place in the array elaboration fixes. The width of the slice gives
//! one bound from the other.
bool Lowering::sliceRange(const Expr& expr, const VType& baseType, VType& range) {
    const bool ascending = expr.text != "downto";
    if (fixedRange(baseType, *expr.b, *expr.c, ascending, range)) return true;
    // A bound can name a constant whose value only a folded call provides
    const auto fixed = [&](const ExprP& boundp, VBound& position) {
        if (indexIn(baseType, *boundp, position)) return true;
        int64_t value = 0;
        if (!baseType.hasStaticBounds() || namesObject(*boundp) || !staticIntFold(boundp, value)) {
            return false;
        }
        position = VBound{value};
        return true;
    };
    VBound left{0};
    VBound right{0};
    const bool leftFixed = fixed(expr.b, left);
    const bool rightFixed = fixed(expr.c, right);
    if (!leftFixed || !rightFixed) {
        int64_t width = 0;
        if ((!leftFixed && !rightFixed) || !sliceWidth(*expr.b, *expr.c, ascending, width)) {
            return false;
        }
        const int64_t distance = ascending ? width - 1 : 1 - width;
        if (leftFixed) {
            right = left.plus(distance);
        } else {
            left = right.plus(-distance);
        }
    }
    range.setBounds(left.offset(), right.offset(), ascending, baseType.originp());
    return true;
}

//! Whether a value is a slice whose width is only known at run time
bool Lowering::isRunWidthSlice(const Expr& value) {
    if (value.kind == Expr::PAREN) return isRunWidthSlice(*value.a);
    int64_t width = 0;
    VType type;
    VType range;
    return value.kind == Expr::SLICE && value.b && value.c
           && !sliceWidth(*value.b, *value.c, value.text != "downto", width)
           && !(typeOfPrefix(*value.a, type) && sliceRange(value, type, range));
}

//! A value for a slice of `type` whose width is only known at run time. A slice of such a width
//! is the array shifted down to its right bound, with other elements above it. So is a string of
//! varying length, with NULs above it.
AstNodeExpr* Lowering::lowerWideValue(const Expr& value, const VType& type) {
    if (!isRunWidthSlice(value)) {
        AstNodeExpr* const valuep = lowerAnyLength(value, &type);
        VType valueType;
        if (!valuep || !noted(value, valueType) || !valueType.varies()) return valuep;
        return rightAligned(valuep, valueType);
    }
    if (value.kind == Expr::PAREN) return lowerWideValue(*value.a, type);
    FileLine* const flp = value.flp;
    std::unique_ptr<AstNodeExpr, NodeDeleter> leftp;
    if (hasToRun(*value.b)) {  // Else only what it executes matters
        leftp.reset(lowerExpr(*value.b, nullptr));
        if (!leftp) return nullptr;
    } else if (checksIndex()) {
        leftp.reset(lowerForCheck(*value.b, nullptr));
    }
    AstNodeExpr* const basep = lowerExpr(*value.a, nullptr);
    if (!basep) return nullptr;
    const VType baseType = typeOfLowered(*value.a, basep);
    AstNodeExpr* const rightp = baseType.isVector() && baseType.elemWidth == type.elemWidth
                                        && baseType.ascending == (value.text != "downto")
                                        && baseType.hasBounds()
                                    ? lowerExpr(*value.c, nullptr)
                                    : nullptr;
    if (!rightp) {
        unsupportedError(flp, "slice of this value with a run-time width");
        basep->deleteTree();
        return nullptr;
    }
    if (checksIndex() && leftp) {
        checkSlice(
            flp,
            CheckBounds{leftp->cloneTree(false), rightp->cloneTree(false), baseType.ascending},
            baseType);
    }
    AstNodeExpr* const shiftedp
        = new AstShiftR{flp, basep, elementOffset(flp, rightp, baseType), baseType.width};
    shiftedp->dtypep(
        findVectorWidth(flp, baseType.kwd, VSigning::UNSIGNED, std::max(baseType.width, 1)));
    return shiftedp;
}

//! Slice assignment with a run-time width: VHDL bounds the result by the source, so every
//! width the arrays allow gets one guarded write with a static width and a run-time offset
AstNodeStmt* Lowering::lowerDynamicSliceAssign(const Stmt& stmt, bool variable) {
    FileLine* const flp = stmt.flp;
    const Expr& slice = *stmt.target;
    const bool ascendingSlice = slice.text != "downto";
    AstNodeExpr* const basep = lowerDesignator(*slice.a, true);
    if (!basep) return nullptr;
    VType baseType;
    if (!typeOfDesignator(*slice.a, baseType)) baseType = typeOfDType(basep->dtypep());
    if (!baseType.isVector() || baseType.elemWidth <= 0 || !baseType.hasBounds()) {
        unsupportedError(flp, "slice of a non-array value with a run-time width");
        basep->deleteTree();
        return nullptr;
    }
    if (ascendingSlice != baseType.ascending) {
        unsupportedError(flp, "slice against the array direction with non-static bounds");
        basep->deleteTree();
        return nullptr;
    }
    const int elemWidth = baseType.elemWidth;
    const int maxCount = baseType.length();
    if (maxCount <= 0) {  // Only what the expressions execute matters
        basep->deleteTree();
        if (lowerUnseenBounds(*slice.b, *slice.c, baseType.indexp.get())) {
            lowerUnseen(*stmt.value, &baseType);
        }
        return nullptr;
    }
    AstNodeExpr* const leftp = lowerExpr(*slice.b, nullptr);
    AstNodeExpr* const rightp = lowerExpr(*slice.c, nullptr);
    if (!rightp || !leftp) {
        basep->deleteTree();
        if (rightp) rightp->deleteTree();
        if (leftp) leftp->deleteTree();
        return nullptr;
    }
    if (checksIndex()) {
        checkSlice(flp,
                   CheckBounds{leftp->cloneTree(false), rightp->cloneTree(false), ascendingSlice},
                   baseType);
    }
    // The value is evaluated once and zero-extended, so every guarded write can take its
    // own part of it (VHDL requires it to be exactly as wide as the slice)
    VType wideType = vectorType(flp, baseType.kwd, baseType.signing, maxCount * elemWidth);
    AstNodeExpr* valuep = lowerWideValue(*stmt.value, baseType);
    if (!valuep) {
        basep->deleteTree();
        rightp->deleteTree();
        leftp->deleteTree();
        return nullptr;
    }
    valuep = resizeExpr(valuep, wideType, flp);
    // The element count, captured once so every guard sees the same value
    VType intT = intType(flp);
    AstNodeExpr* countDiffp
        = new AstSub{flp, ascendingSlice ? rightp->cloneTree(false) : leftp->cloneTree(false),
                     ascendingSlice ? leftp->cloneTree(false) : rightp->cloneTree(false)};
    countDiffp->dtypep(intT.dtp);
    AstNodeExpr* const countp = new AstAdd{flp, countDiffp, makeIntConst(flp, 1)};
    countp->dtypep(intT.dtp);
    AstVar* const countVarp
        = new AstVar{flp, VVarType::VAR, "__Vslice_" + std::to_string(++m_loopSeq), intT.dtp};
    m_modp->addStmtsp(countVarp);
    AstNodeStmt* headp = new AstAssign{flp, new AstVarRef{flp, countVarp, VAccess::WRITE}, countp};
    if (!VN_IS(valuep, Const)) {  // A write may change what the value reads
        AstVar* const valueVarp
            = newInternalVar(flp, "__Vslice_" + std::to_string(++m_loopSeq), valuep->dtypep());
        m_modp->addStmtsp(valueVarp);
        headp = AstNode::addNext<AstNodeStmt, AstNodeStmt>(
            headp, newVariableAssign(flp, new AstVarRef{flp, valueVarp, VAccess::WRITE}, valuep));
        valuep = new AstVarRef{flp, valueVarp, VAccess::READ};
    }
    // The right operand is the selection's least significant element
    AstNodeExpr* const offsetp = elementOffset(flp, rightp, baseType);
    for (int i = 0; i < maxCount; ++i) {
        AstNodeExpr* const condp
            = new AstGt{flp, new AstVarRef{flp, countVarp, VAccess::READ}, makeIntConst(flp, i)};
        condp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        AstNodeExpr* const offsetAddp
            = new AstAdd{flp, offsetp->cloneTree(false), makeIntConst(flp, i * elemWidth)};
        offsetAddp->dtypep(intT.dtp);
        AstSel* const lhsp = new AstSel{flp, basep->cloneTree(false), offsetAddp, elemWidth};
        lhsp->dtypep(findVectorWidth(flp, baseType.kwd, baseType.signing, elemWidth));
        AstSel* const rhsp = new AstSel{flp, valuep->cloneTree(false),
                                        makeIntConst(flp, i * elemWidth), elemWidth};
        rhsp->dtypep(findVectorWidth(flp, baseType.kwd, baseType.signing, elemWidth));
        AstNodeStmt* const assignp
            = variable ? static_cast<AstNodeStmt*>(newVariableAssign(flp, lhsp, rhsp))
                       : static_cast<AstNodeStmt*>(new AstAssignDly{flp, lhsp, rhsp});
        headp = AstNode::addNext<AstNodeStmt, AstNodeStmt>(
            headp, new AstIf{flp, condp, assignp, nullptr});
    }
    basep->deleteTree();
    offsetp->deleteTree();
    leftp->deleteTree();
    valuep->deleteTree();
    return headp;
}

AstNodeExpr* Lowering::lowerCond(const Expr& expr) {
    FileLine* const flp = expr.flp;
    // A condition that is static folds to a constant, so the body of a pure function
    // used as an elaboration-time check is never lowered
    bool condValue = false;
    if (foldCond(expr, condValue)) {
        return makeVectorConst(flp, logicType(flp), condValue ? 1 : 0);
    }
    VType boolT = logicType(flp);
    boolT.basep = m_std.booleanp;
    AstNodeExpr* condp = lowerExpr(expr, &boolT);
    if (!condp) return nullptr;
    UASSERT_OBJ(condp->width() == 1, condp, "Condition that is not a boolean");
    return condp;
}

//! Type of a designator (name, selected name, index or slice) when it is known
bool Lowering::typeOfDesignator(const Expr& expr, VType& out) const {
    switch (expr.kind) {
    case Expr::ATTR: {
        if (isDrivingValue(expr) || expr.text == "subtype") {
            return expr.a && typeOfDesignator(*expr.a, out);
        }
        if (expr.text != "element" || !expr.a) return false;
        VType base;
        if (!typeOfDesignator(*expr.a, base) || !base.basep || !base.isVector()) return false;
        out = arrayElement(base, expr.flp);
        return true;
    }
    case Expr::CONVERSION: {
        // Its value has the bounds of the mark, if that has any
        const VType* const typep = findType(expr.declp);
        if (!typep) return false;
        out = *typep;
        return out.isVector() && out.dtp && out.isConstrained();
    }
    case Expr::NAME: {
        const VType* const typep = typeOfName(expr);
        if (typep) {
            out = *typep;
            return true;
        }
        // An alias has the bounds of its mark, else the type of its designator
        const Object* const aliasp = localAlias(expr);
        if (!aliasp) return false;
        if (aliasp->typed) {
            out = aliasp->type;
            return true;
        }
        const AliasScope scope{*this, *aliasp};
        return typeOfDesignator(*aliasp->designatorp, out);
    }
    case Expr::SELECTED: {
        VType prefixType;
        if (!expr.a || !typeOfPrefix(*expr.a, prefixType)) return false;
        if (prefixType.kind != VType::RECORD) return false;
        const int position = prefixType.indexOf(expr.text);
        if (position < 0) return false;
        out = *prefixType.fields[static_cast<std::size_t>(position)].type;
        return out.dtp || !selectsFromCall(expr);
    }
    case Expr::INDEX:
    case Expr::SLICE: {
        VType prefixType;
        if (!expr.a || !typeOfPrefix(indexedPrefix(expr), prefixType)) return false;
        if (prefixType.kind == VType::LINE && expr.kind == Expr::INDEX) {
            out = vectorType(expr.flp, VBasicDTypeKwd::LOGIC, VSigning::NOSIGN, 8);
            out.basep = m_std.characterp;
            return true;
        }
        if (!prefixType.isVector()) return false;
        if (expr.kind == Expr::INDEX && !isNamedSlice(expr)) {
            // One level per index: `m(i, j)` of a two-dimensional array names the
            // element, not the inner array
            VType current = prefixType;
            for (std::size_t i = 0; i < expr.args.size(); ++i) {
                if (!current.isVector()) return false;
                current = elementType(current, expr.flp);
            }
            out = current;
            return out.dtp || !selectsFromCall(expr);
        }
        // A slice keeps the element type over the sliced index range
        VType range;
        if (expr.kind == Expr::INDEX
                ? !knownRange(*expr.args[0], range)
                : !fixedRange(prefixType, *expr.b, *expr.c, expr.text == "to", range)) {
            return false;
        }
        out = prefixType;
        out.takeBounds(range);
        out.setArrayWidth();
        out.dtp = findVectorWidth(expr.flp, out.kwd, out.signing, out.width);
        return true;
    }
    default: return false;
    }
}

const VType* Lowering::typeOfName(const Expr& expr) const {
    if (expr.kind != Expr::NAME) return nullptr;
    if (const InlineBinding* const bindingp = findBinding(expr)) {
        return bindingp->type.dtp ? &bindingp->type : nullptr;
    }
    if (const Object* const objectp = findObject(expr)) return objectp->typep();
    const auto it = m_designp->deferredConstants.find(expr.declp);
    if (it != m_designp->deferredConstants.end()) return it->second.get();
    // A type mark names no object, but `subtype'range` takes its bounds
    return findType(expr.declp);
}

//! Whether the value of an array attribute depends on calls in its prefix that may have an effect.
//! The type of an element or a field has the bounds, so its name is not evaluated.
bool Lowering::prefixHasEffect(const Expr& prefix) const {
    const Expr* namep = &prefix;
    while (namep->kind == Expr::INDEX || namep->kind == Expr::SELECTED) namep = namep->a.get();
    return hasToRun(*namep);
}

//! The type of the prefix of an index, slice or record element. The value of a call has a packed
//! data type, which does not tell the elements of a nested array apart.
bool Lowering::typeOfPrefix(const Expr& prefix, VType& out) const {
    return typeOfDesignator(prefix, out) || (prefix.kind == Expr::CALL && actualType(prefix, out));
}

//! The type a function call returns, whose bounds only the call itself fixes
bool Lowering::typeOfCall(const Expr& call, VType& out) {
    const bool image = call.kind == Expr::ATTR && call.text == "image";  // Also a function
    return (call.kind == Expr::CALL || image) && typeOfUnused(call, out);
}

bool Lowering::resolveAttrDesignator(FileLine* flp, const Expr& prefix, AttrTypeInfo& info) {
    // A designator prefix such as a record element has no name to look up, but its
    // declared type fixes every static attribute, so resolve the type instead
    if (!typeOfDesignator(prefix, info.resolved) && !typeOfCall(prefix, info.resolved)) {
        if (prefix.kind != Expr::CALL) unsupportedError(flp, "attribute of a non-name prefix");
        return false;
    }
    info.typep = &info.resolved;
    return true;
}

void Lowering::resolveAttrNameType(FileLine* flp, const Expr& prefix, AttrTypeInfo& info) {
    if (!info.typep) info.typep = typeOfName(prefix);
    if (!info.typep && localAlias(prefix) && typeOfDesignator(prefix, info.resolved)) {
        info.typep = &info.resolved;
    }
    if (!info.typep) {
        info.typep = findType(prefix.declp);
        info.typeMark = info.typep;
    }
    const std::string& mark = standardMark(prefix.declp);
    if (!info.typep && predefinedIntegerType(flp, mark, info.predefined)) {
        info.typep = &info.predefined;
        info.typeMark = true;
    }
    if (!info.typep && predefinedEnum(flp, mark, info.resolved)) {
        info.typep = &info.resolved;
        info.typeMark = true;
    }
    if (!info.typep
        && (mark == "character" || mark == "boolean" || mark == "bit" || mark == "real"
            || mark == "std_logic" || mark == "std_ulogic")) {
        // These predefined types are modelled directly rather than as entries in m_types;
        // resolve them so their attributes reach below
        if (resolveType(specOf(prefix, flp), info.resolved)) {
            info.typep = &info.resolved;
            info.typeMark = true;
        }
    }
}

AstNodeExpr* Lowering::lowerEventAttr(const Expr& expr) {
    EventTest test;
    return eventTest(*expr.a, test) ? new AstVarRef{expr.flp, test.eventp, VAccess::READ}
                                    : nullptr;
}

AstNodeExpr* Lowering::lowerLogicMarkAttr(FileLine* flp, const Expr& expr,
                                          const std::string& attribute, const VType& type) {
    // IEEE 1076-2008 16.2.2 gives every scalar type the discrete attribute set. The logic types
    // are one-bit scalars here, but '0' and '1' have the positions that they have in std_ulogic.
    static const std::string levels{"UX01ZWLH-"};
    const int zero = isLogicType(expr.a->basep) ? 2 : 0;
    VType range = type;
    if (!range.scalarRange) range.setBounds(zero, zero + 1, true);
    const auto value = [&](int64_t position) {
        return bitConst(flp, scalarValue(type, static_cast<int>(position)) ? '1' : '0');
    };
    if (attribute == "left") return value(range.staticLeft());
    if (attribute == "right") return value(range.staticRight());
    if (attribute == "low") return value(range.staticLow());
    if (attribute == "high") return value(range.staticHigh());
    if (attribute == "ascending") return bitConst(flp, range.ascending ? '1' : '0');
    if (expr.args.size() != 1) {
        unsupportedError(flp, "attribute '" + attribute + "' without one argument");
        return nullptr;
    }
    AstNodeExpr* const argp = lowerExpr(*expr.args[0], &type);
    if (!argp) return nullptr;
    if (attribute == "pos") {
        AstNodeExpr* const positionp = resizeExpr(argp, intType(flp), flp);
        if (!zero) return positionp;
        AstNodeExpr* const sump = new AstAdd{flp, makeIntConst(flp, zero), positionp};
        sump->dtypep(positionp->dtypep());
        return sump;
    }
    if (attribute == "val") {
        const AstConst* const argConstp = VN_CAST(argp, Const);
        if (argConstp) {
            const int64_t position = static_cast<int64_t>(argConstp->num().toUInt());
            argp->deleteTree();
            if (position < 0 || position >= (zero ? static_cast<int64_t>(levels.size()) : 2)) {
                flp->v3error("VHDL: 'val outside the range of the type.");
                return nullptr;
            }
            Expr literal{Expr::CHAR_LIT};
            literal.flp = flp;
            literal.charValue = zero       ? levels[static_cast<size_t>(position)]
                                : position ? '1'
                                           : '0';
            return lowerExpr(literal, &type);
        }
        return resizeExpr(argp, type, flp);  // The least significant bit is the level
    }
    unsupportedError(flp, "attribute '" + attribute + "' of a logic mark");
    argp->deleteTree();
    return nullptr;
}

AstNodeExpr* Lowering::lowerCharacterAttr(FileLine* flp, const Expr& expr,
                                          const std::string& attribute, const VType& type) {
    // Discrete-type attributes of the predefined `character` type. It is an 8-bit
    // unsigned code, so a value's position and code coincide; succ/pred step the
    // code and wrap at 255 back to 0.
    if (attribute == "pos" || attribute == "val" || attribute == "succ" || attribute == "pred") {
        UASSERT_OBJ(expr.args.size() == 1, flp, "Attribute without its operand");
        AstNodeExpr* const argp = lowerExpr(*expr.args[0], &type);
        if (!argp) return nullptr;
        if (attribute == "pos") return resizeExpr(argp, intType(flp), flp);
        if (attribute == "val") return resizeExpr(argp, type, flp);
        AstNodeExpr* const onep = makeVectorConst(flp, type, 1);
        AstNodeExpr* const basep = resizeExpr(argp, type, flp);
        AstNodeExpr* const resultp = attribute == "succ"
                                         ? static_cast<AstNodeExpr*>(new AstAdd{flp, basep, onep})
                                         : static_cast<AstNodeExpr*>(new AstSub{flp, basep, onep});
        resultp->dtypep(type.dtp);
        return resultp;
    }
    VType range = type;
    indexTypeBounds(range);
    if (attribute == "left") return makeVectorConst(flp, type, range.staticLeft());
    if (attribute == "right") return makeVectorConst(flp, type, range.staticRight());
    if (attribute == "low") return makeVectorConst(flp, type, range.staticLow());
    if (attribute == "high") return makeVectorConst(flp, type, range.staticHigh());
    if (attribute == "ascending") return bitConst(flp, range.ascending ? '1' : '0');
    unsupportedError(flp, "character attribute '" + attribute + "'");
    return nullptr;
}

AstNodeExpr* Lowering::lowerEnumAttr(FileLine* flp, const Expr& expr, const std::string& attribute,
                                     const VType& type) {
    const int count = static_cast<int>(type.literals.size());
    AstNodeDType* const enumDtp = type.dtp;
    auto enumConst = [&](int position) -> AstNodeExpr* {
        AstConst* const constp
            = new AstConst{flp, V3Number{flp, type.width, static_cast<uint32_t>(position)}};
        constp->dtypep(enumDtp);
        return constp;
    };
    // A subtype has bounds of its own
    const bool bounded = type.hasStaticBounds();
    if (attribute == "left") return enumConst(bounded ? type.staticLeft() : 0);
    if (attribute == "right") return enumConst(bounded ? type.staticRight() : count - 1);
    if (attribute == "low") return enumConst(bounded ? type.staticLow() : 0);
    if (attribute == "high") return enumConst(bounded ? type.staticHigh() : count - 1);
    UASSERT_OBJ(attribute != "length", flp, "Length of a type that is not an array");
    // The remaining enumeration attributes are functions of one value. An enumeration
    // ascends, so 'rightof and 'leftof are its 'succ and 'pred.
    const std::string step = attribute == "rightof"  ? "succ"
                             : attribute == "leftof" ? "pred"
                                                     : attribute;
    if (expr.args.size() != 1) {
        unsupportedError(flp, "enumeration attribute '" + attribute + "' without one argument");
        return nullptr;
    }
    AstNodeExpr* argp = lowerExpr(*expr.args[0], attribute == "val" ? nullptr : &type);
    if (!argp) return nullptr;
    // A static argument gives a constant result, which constants may use. The source
    // is evaluated, since narrowing the lowered value to the type hides the constant.
    int64_t staticPos = 0;
    const bool isStatic = evalInt(*expr.args[0], staticPos);
    argp = resizeExpr(argp, type, flp);
    const bool constArg = isStatic;
    const int64_t position = isStatic ? staticPos : 0;
    if (attribute == "pos" || attribute == "to_integer") {
        if (constArg) {
            argp->deleteTree();
            return makeIntConst(flp, position);
        }
        return resizeExpr(argp, intType(flp), flp);
    }
    if (attribute == "val") {
        if (constArg) {
            argp->deleteTree();
            // IEEE 1076-2008 16.2.2: 'val outside the type's range is an error, not a
            // value that matches no literal
            if (position < 0 || position >= count) {
                flp->v3error("VHDL: 'val outside the range of the type.");
                return nullptr;
            }
            return enumConst(position);
        }
        return resizeExpr(argp, type, flp);
    }
    if ((step == "succ" || step == "pred") && constArg) {
        argp->deleteTree();
        if ((step == "succ" && position == count - 1) || (step == "pred" && position == 0)) {
            flp->v3error("VHDL: '" + attribute + "' of the " + (step == "succ" ? "last" : "first")
                         + " enumeration literal is outside the type.");
            return nullptr;
        }
        const int64_t stepped = step == "succ" ? position + 1 : position - 1;
        return enumConst(stepped);
    }
    if (step == "succ" || step == "pred") {
        const bool succ = step == "succ";
        AstNodeExpr* const atLimitp
            = new AstEq{flp, argp->cloneTree(false), enumConst(succ ? count - 1 : 0)};
        atLimitp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        // Arithmetic on an enumeration type is not something the width pass accepts, so
        // step the position in the type's vector form and cast the result back
        AstNodeDType* const bitsDtp
            = findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, type.width);
        AstNodeExpr* const argBitsp = new AstCast{flp, argp, bitsDtp};
        AstNodeExpr* const oneBitsp = new AstCast{flp, enumConst(1), bitsDtp};
        AstNodeExpr* const steppedp
            = succ ? static_cast<AstNodeExpr*>(new AstAdd{flp, argBitsp, oneBitsp})
                   : static_cast<AstNodeExpr*>(new AstSub{flp, argBitsp, oneBitsp});
        steppedp->dtypep(bitsDtp);
        AstNodeExpr* const steppedEnump = new AstCast{flp, steppedp, enumDtp};
        steppedEnump->dtypep(enumDtp);
        AstCond* const resultp = new AstCond{flp, atLimitp->cloneTree(false),
                                             enumConst(succ ? 0 : count - 1), steppedEnump};
        resultp->dtypep(enumDtp);
        if (!m_modp) {
            atLimitp->deleteTree();
            return resultp;
        }
        // A dynamic argument can reach the end literal at run time, where VHDL requires a
        // bound-check failure rather than a wrap. The check is part of the value, so it only
        // runs where the value is read.
        return new AstExprStmt{
            flp,
            makeRuntimeErrorStmt(flp, atLimitp,
                                 "VHDL: '" + attribute + "' of the " + (succ ? "last" : "first")
                                     + " enumeration literal is outside the type"),
            resultp};
    }
    unsupportedError(flp, "enumeration attribute '" + attribute + "'");
    return nullptr;
}

AstNodeExpr* Lowering::lowerAttrWithArgs(FileLine* flp, const Expr& expr,
                                         const std::string& attribute, const VType& type) {
    // An attribute of a type mark with an argument folds statically, so a value path can
    // use the same answer a constant gets
    int64_t folded = 0;
    if (evalInt(expr, folded)) {
        return type.isPhysical() ? makeTimeConst(flp, folded) : makeIntConst(flp, folded);
    }
    const bool stepAttr = attribute == "succ" || attribute == "pred" || attribute == "leftof"
                          || attribute == "rightof";
    const bool boolType = type.kind == VType::LOGIC && type.isBoolean();
    if (expr.args.size() == 1 && (type.kind == VType::INT || boolType)
        && (attribute == "pos" || attribute == "val")) {
        AstNodeExpr* const argp = lowerExpr(*expr.args[0], &type);
        if (!argp) return nullptr;
        // The position of a physical value is a universal integer, which may need 64 bits
        if (type.isInt() && !type.isPhysical()) return argp;
        return resizeExpr(argp, attribute == "pos" && boolType ? intType(flp) : type, flp);
    }
    if (expr.args.size() == 1 && stepAttr && type.kind == VType::INT && type.width == 32) {
        AstNodeExpr* argp = lowerExpr(*expr.args[0], &type);
        if (!argp) return nullptr;
        argp = resizeExpr(argp, type, flp);
        const bool up = attribute == "succ" || (attribute == "rightof" && type.ascending)
                        || (attribute == "leftof" && !type.ascending);
        AstNodeExpr* const atLimitp = new AstEq{flp, argp->cloneTree(false),
                                                makeIndex(flp, up ? type.high() : type.low())};
        atLimitp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        AstNodeExpr* const resultp
            = up ? static_cast<AstNodeExpr*>(new AstAdd{flp, argp, makeIntConst(flp, 1)})
                 : static_cast<AstNodeExpr*>(new AstSub{flp, argp, makeIntConst(flp, 1)});
        resultp->dtypep(type.dtp);
        if (!m_modp) {
            atLimitp->deleteTree();
            return resultp;
        }
        // The neighbour of the last value is outside the type, a bound-check failure in VHDL
        // rather than a wrap. The check runs only where the value is read.
        return new AstExprStmt{flp,
                               makeRuntimeErrorStmt(flp, atLimitp,
                                                    "VHDL: '" + attribute + "' of the "
                                                        + (up ? "last" : "first")
                                                        + " value is outside the type"),
                               resultp};
    }
    unsupportedError(flp, "attribute '" + attribute + "' with arguments");
    return nullptr;
}

AstNodeExpr* Lowering::lowerRangeAttr(FileLine* flp, const std::string& attribute,
                                      const VType& type) {
    if (attribute == "ascending" ? !type.hasDirection()
                                 : !type.hasBounds() && attribute != "length") {
        unsupportedError(flp,
                         "attribute '" + attribute + "' of a value whose bounds are not static");
        return nullptr;
    }
    if (attribute == "length") {
        UASSERT_OBJ(type.isVector(), flp, "Length of a type that is not an array");
        return makeIntConst(flp, type.length());
    }
    if (attribute == "ascending") return bitConst(flp, type.ascending ? '1' : '0');
    if (attribute != "low" && attribute != "high" && attribute != "left" && attribute != "right") {
        unsupportedError(flp, "attribute '" + attribute + "'");
        return nullptr;
    }
    if (type.isPhysical()) {
        return makeTimeConst(flp, attribute == "low"    ? type.staticLow()
                                  : attribute == "high" ? type.staticHigh()
                                  : attribute == "left" ? type.staticLeft()
                                                        : type.staticRight());
    }
    return makeIndex(flp, attribute == "low"    ? type.low()
                          : attribute == "high" ? type.high()
                          : attribute == "left" ? type.left()
                                                : type.right());
}

//! `s'driving_value`, what the process drives s with. That is the value of s if the process is
//! the only driver, which checkDrivingValues sees to
AstNodeExpr* Lowering::lowerDrivingValue(const Expr& expr) {
    AstNodeExpr* const valuep = lowerDesignator(*expr.a, false);
    if (!valuep) return nullptr;
    bool inout = false;
    valuep->foreach([&](const AstVarRef* refp) {
        if (m_variables.count(refp->varp())) return;  // Of an index
        inout = inout || refp->varp()->isInout();
        m_designp->drivingValues.emplace_back(refp->varp(), expr.flp);
    });
    if (!inout) return valuep;
    unsupportedError(expr.flp, "attribute 'driving_value' of an inout port");
    valuep->deleteTree();
    return nullptr;
}

//! `'path_name` or `'instance_name` of this unit or of an object it declares. The path to any
//! other unit differs between the instances of its one module.
AstNodeExpr* Lowering::lowerPathName(const Expr& expr) {
    const std::string& name = expr.a->text;
    const bool unit = !expr.a->declp && (name == m_entityName || name == m_archName);
    const auto it = m_objects.find(expr.a->declp);
    const auto outerIt = m_moduleScope.objects.find(expr.a->declp);
    const bool object
        = it && it->second.isVariable()
          && (m_localParts.empty() || (outerIt && outerIt->second.varp == it->second.varp));
    if (expr.a->kind != Expr::NAME || m_designp->subEntities.count(m_entityName)
        || m_entityName.empty() || !(unit || object)) {
        unsupportedError(expr.flp, "attribute '" + expr.text
                                       + "' of anything but a top entity and its own signals");
        return nullptr;
    }
    const std::string arch = expr.text == "instance_name" ? "(" + m_archName + ")" : "";
    return makeStringConst(expr.flp, ":" + m_entityName + arch + ":" + (unit ? "" : name));
}

//! The record of what happened to a signal, or to a static part of one
Lowering::SignalHistory& Lowering::historyOf(AstNodeExpr* signalp, AstVar* varp, int lsb) {
    SignalHistory& history = m_histories[std::make_tuple(varp, lsb, signalp->width())];
    if (history.alwaysp) return history;
    FileLine* const flp = signalp->fileline();
    history.prefix = "__Vhist_" + std::to_string(++m_loopSeq) + "__";
    history.signalp = signalp->cloneTree(false);
    history.alwaysp = new AstAlways{
        flp, VAlwaysKwd::ALWAYS,
        new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_CHANGED, history.signalp}}, nullptr};
    m_modp->addStmtsp(history.alwaysp);
    m_designp->processes.emplace(
        history.alwaysp,
        Design::ProcessInfo{Design::ProcessInfo::OTHER, {}, {}, {}, {}, {}, false});
    history.beforep
        = newHistoryVar(history, "before", signalp->dtypep(), history.signalp->cloneTree(false),
                        history.signalp->cloneTree(false));
    return history;
}

//! A variable of a history: its value at the start, and the one an event gives it a delta later
AstVar* Lowering::newHistoryVar(SignalHistory& history, const std::string& name, AstNodeDType* dtp,
                                AstNodeExpr* initialp, AstNodeExpr* eventp, AstNode* delayp) {
    FileLine* const flp = history.signalp->fileline();
    AstVar* const varp = newInternalVar(flp, history.prefix + name, dtp);
    m_modp->addStmtsp(varp);
    m_modp->addStmtsp(new AstInitialStatic{
        flp, new AstAssign{flp, new AstVarRef{flp, varp, VAccess::WRITE}, initialp}});
    history.alwaysp->addStmtsp(
        new AstAssignDly{flp, new AstVarRef{flp, varp, VAccess::WRITE}, eventp, delayp});
    return varp;
}

//! Whether an attribute tells what happened to a signal before (IEEE 1076-2008 16.2.4)
bool Lowering::isHistoryAttribute(const std::string& name) {
    return isSignalAttribute(name) || name == "active" || name == "last_active"
           || name == "last_event" || name == "last_value";
}

//! Lower an attribute of the history of a signal. The history is one delta behind the signal,
//! so in the delta of an event the signal differs from its value there. No order between the
//! processes that read the history and the one that updates it matters then.
AstNodeExpr* Lowering::lowerHistoryAttr(const Expr& expr) {
    FileLine* const flp = expr.flp;
    const std::string& attribute = expr.text;
    AstNodeExpr* signalp = lowerDesignator(*expr.a, false);
    if (!signalp) return nullptr;
    AstVarRef* const refp = VN_CAST(signalp->baseFromp(true), VarRef);
    int lsb = 0;
    int width = 0;
    if (!refp || !m_modp || m_variables.count(refp->varp()) || !selectedBits(refp, lsb, width)) {
        flp->v3error("VHDL: prefix of attribute '" + attribute
                     + "' is not a static signal name (IEEE 1076-2008 16.2.4).");
        signalp->deleteTree();
        return nullptr;
    }
    AstVar* varp = refp->varp();
    const VType time = timeType(flp);
    int64_t fs = 0;
    if (!expr.args.empty()) {
        if (!staticIntFold(expr.args[0], fs) || fs < 0) {
            if (fs < 0) {
                flp->v3error("VHDL: parameter of attribute '" + attribute
                             + "' is negative (IEEE 1076-2008 16.2.4).");
            } else {
                unsupportedError(flp, "parameter of attribute '" + attribute + "'");
            }
            signalp->deleteTree();
            return nullptr;
        }
    }
    // Those about time belong to test benches
    const bool timed = !expr.args.empty() || attribute == "delayed" || attribute == "last_event"
                       || attribute == "last_active";
    auditNote(flp, timed ? V3ErrorCode::VHDLUNCHECKED : V3ErrorCode::VHDLAUDIT,
              "Attribute '" + attribute + "' of a signal has no hardware"
                  + (timed ? "" : "; compare the signal with a copy of it in a register"));
    const auto read = [&](AstVar* readp) { return new AstVarRef{flp, readp, VAccess::READ}; };
    const bool transaction = attribute == "transaction" || attribute == "quiet"
                             || attribute == "active" || attribute == "last_active";
    if (transaction) {
        if (signalp != refp) {
            unsupportedError(flp, "attribute '" + attribute + "' of a part of a signal");
            signalp->deleteTree();
            return nullptr;
        }
        // The other attributes are those of the events of 'transaction
        Transactions& toggle = m_transactions[varp];
        if (!toggle.togglep) {
            toggle.flp = flp;
            toggle.togglep = newInternalVar(
                flp, "__Vtrans_" + std::to_string(++m_loopSeq) + "__" + varp->name(),
                findBasic(flp, VBasicDTypeKwd::BIT));
            m_modp->addStmtsp(toggle.togglep);
        }
        varp = toggle.togglep;
        lsb = 0;
        VL_DO_DANGLING(signalp->deleteTree(), signalp);
        signalp = read(varp);
        if (attribute == "transaction") return signalp;
    }
    SignalHistory& history = historyOf(signalp, varp, lsb);
    if (attribute == "delayed" && !fs) {
        VL_DO_DANGLING(signalp->deleteTree(), signalp);
        return read(history.beforep);
    }
    if (attribute == "delayed") {
        AstVar*& delayedp = history.delayedps[fs];
        if (!delayedp) {
            delayedp = newHistoryVar(history, "delayed" + std::to_string(fs), signalp->dtypep(),
                                     signalp->cloneTree(false), signalp->cloneTree(false),
                                     makeDelay(flp, makeTimeConst(flp, fs)));
        }
        VL_DO_DANGLING(signalp->deleteTree(), signalp);
        return read(delayedp);
    }
    AstNodeDType* const bitp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    AstNodeExpr* const eventp = makeChanged(flp, signalp, read(history.beforep));
    if (attribute == "active") return eventp;
    if (attribute == "last_value") {
        if (!history.lastp) {
            history.lastp
                = newHistoryVar(history, "last", history.signalp->dtypep(),
                                history.signalp->cloneTree(false), read(history.beforep));
        }
        AstCond* const valuep
            = new AstCond{flp, eventp, read(history.beforep), read(history.lastp)};
        valuep->dtypep(history.signalp->dtypep());
        return valuep;
    }
    if (attribute == "last_event" || attribute == "last_active") {
        if (!history.timep) {
            history.timep
                = newHistoryVar(history, "time", time.dtp, makeTimeConst(flp, -1), makeNow(flp));
        }
        const auto choose = [&](AstNodeExpr* condp, AstNodeExpr* thenp, AstNodeExpr* elsep) {
            condp->dtypep(bitp);
            AstCond* const chosenp = new AstCond{flp, condp, thenp, elsep};
            chosenp->dtypep(time.dtp);
            return chosenp;
        };
        AstNodeExpr* const sincep = new AstSub{flp, makeNow(flp), read(history.timep)};
        sincep->dtypep(time.dtp);
        // TIME'HIGH if there was none
        return choose(eventp, makeTimeConst(flp, 0),
                      choose(new AstLtS{flp, read(history.timep), makeTimeConst(flp, 0)},
                             makeTimeConst(flp, time.staticRight()), sincep));
    }
    // 'stable or 'quiet
    AstNodeExpr* stablep = new AstNot{flp, eventp};
    stablep->dtypep(bitp);
    if (!fs) return stablep;
    // The number of the last event arrives when it is this long ago
    AstNodeDType* const countDtp = findBasic(flp, VBasicDTypeKwd::UINT32);
    const auto nextCount = [&]() {
        AstNodeExpr* const nextp = new AstAdd{flp, read(history.countp), makeIntConst(flp, 1)};
        nextp->dtypep(countDtp);
        return nextp;
    };
    if (!history.countp) {
        // Its event reads the variable itself
        history.countp = newInternalVar(flp, history.prefix + "count", countDtp);
        m_modp->addStmtsp(history.countp);
        m_modp->addStmtsp(new AstInitialStatic{
            flp, new AstAssign{flp, new AstVarRef{flp, history.countp, VAccess::WRITE},
                               makeIntConst(flp, 0)}});
        history.alwaysp->addStmtsp(new AstAssignDly{
            flp, new AstVarRef{flp, history.countp, VAccess::WRITE}, nextCount()});
    }
    AstVar*& passedp = history.passedps[fs];
    if (!passedp) {
        passedp
            = newHistoryVar(history, "passed" + std::to_string(fs), countDtp, makeIntConst(flp, 0),
                            nextCount(), makeDelay(flp, makeTimeConst(flp, fs)));
    }
    AstNodeExpr* const quietp = new AstEq{flp, read(passedp), read(history.countp)};
    quietp->dtypep(bitp);
    stablep = new AstAnd{flp, stablep, quietp};
    stablep->dtypep(bitp);
    return stablep;
}

//! Toggle the 'transaction of a signal along with every assignment to it. One statement or
//! several make one transaction in a delta, as each writes the inverse of the same old value.
void Lowering::emitTransactions() {
    for (const auto& entry : m_transactions) {
        AstVar* const varp = entry.first;
        FileLine* const flp = entry.second.flp;
        std::vector<AstNodeStmt*> assignps;
        bool refused = varp->isNonOutput();
        for (AstNode* nodep = m_modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            const bool process = VN_IS(nodep, NodeProcedure);
            // What gives the signal its initial value is no transaction
            nodep->foreach([&](AstVarRef* refp) {
                if (refp->varp() != varp || !refp->access().isWriteOrRW()) return;
                AstNode* stmtp = refp;
                while (stmtp != nodep && !VN_IS(stmtp, NodeStmt)) stmtp = stmtp->backp();
                if (VN_IS(stmtp, AssignDly)) {
                    assignps.push_back(VN_AS(stmtp, NodeStmt));
                } else if (!process || !VN_IS(stmtp, Assign)) {
                    refused = true;
                }
            });
        }
        if (refused) {
            unsupportedError(flp, "'transaction, 'active, 'quiet or 'last_active of a signal"
                                  " not driven by the processes of its unit alone");
            continue;
        }
        for (AstNodeStmt* const assignp : assignps) {
            AstNodeExpr* const inversep
                = new AstNot{flp, new AstVarRef{flp, entry.second.togglep, VAccess::READ}};
            inversep->dtypeFrom(entry.second.togglep);
            assignp->addNextHere(new AstAssignDly{
                flp, new AstVarRef{flp, entry.second.togglep, VAccess::WRITE}, inversep});
        }
    }
    m_transactions.clear();
    m_histories.clear();
}

//! An attribute of a line. Its text begins at 1, also after a part of it has been read.
AstNodeExpr* Lowering::lineAttribute(FileLine* flp, const std::string& attribute,
                                     const Expr& line) {
    if (attribute == "left" || attribute == "low") return makeIntConst(flp, 1);
    if (attribute == "length" || attribute == "right" || attribute == "high") {
        AstNodeExpr* const linep = lowerDesignator(line, false);
        return linep ? new AstLenN{flp, linep} : nullptr;
    }
    unsupportedError(flp, "attribute '" + attribute + "' of a line");
    return nullptr;
}

//! The character `l(i)` of a line
AstNodeExpr* Lowering::lineElement(const Expr& expr, AstNodeExpr* linep) {
    FileLine* const flp = expr.flp;
    const AstVarRef* const refp = VN_CAST(linep, VarRef);
    AstNodeExpr* indexp = nullptr;
    if (expr.args.size() != 1 || !refp || refp->access() != VAccess::READ) {
        unsupportedError(flp, "assignment to a part of a line");
    } else {
        const VType type = intType(flp);
        indexp = lowerExpr(*expr.args[0], &type);
    }
    if (!indexp) {
        linep->deleteTree();
        return nullptr;
    }
    AstNodeExpr* const placep
        = new AstSub{flp, resizeExpr(indexp, intType(flp), flp), makeIntConst(flp, 1)};
    placep->dtypep(intType(flp).dtp);
    AstNodeExpr* const charp = new AstGetcN{flp, linep, placep};
    charp->dtypep(vectorType(flp, VBasicDTypeKwd::LOGIC, VSigning::NOSIGN, 8).dtp);
    return charp;
}

AstNodeExpr* Lowering::lowerAttr(const Expr& expr) {
    FileLine* const flp = expr.flp;
    const std::string& attribute = expr.text;
    if (attribute == "driving_value") return lowerDrivingValue(expr);
    if (attribute == "instance_name" || attribute == "path_name") return lowerPathName(expr);
    if (const ExprP literalp = valueLiteral(expr)) return lowerExpr(*literalp, nullptr);
    if (attribute == "image" && expr.a) return lowerImage(expr);
    if (attribute == "event" && expr.a) return lowerEventAttr(expr);
    if (expr.a && isHistoryAttribute(attribute)) return lowerHistoryAttr(expr);
    AttrTypeInfo info;
    if (!expr.a) {
        unsupportedError(flp, "attribute of a non-name prefix");
        return nullptr;
    }
    // Only an object can be the prefix (IEEE 1076-2008 16.2), but some tools allow a call
    if (prefixHasEffect(*expr.a)) {
        unsupportedError(flp, "attribute of a prefix whose calls may have an effect");
        return nullptr;
    }
    double bound = 0.0;
    if (evalRealBound(expr, bound)) return makeRealConst(flp, bound);
    if (expr.a->kind != Expr::NAME && !resolveAttrDesignator(flp, *expr.a, info)) return nullptr;
    // Otherwise the prefix is either a declared name or a type mark
    resolveAttrNameType(flp, *expr.a, info);
    // Also a subtype of a logic type, whose bounds are its own
    if ((info.typeMark && (isLogicType(expr.a->basep) || isBitType(expr.a->basep)))
        || (info.typep && isIndexRangeAttribute(attribute)
            && (info.typep->kind == VType::LOGIC || info.typep->kind == VType::BIT))) {
        return lowerLogicMarkAttr(flp, expr, attribute, *info.typep);
    }
    if (!info.typep) {
        unsupportedError(flp, "attribute '" + attribute + "' of an unresolved name");
        return nullptr;
    }
    if (info.typep->kind == VType::LINE) return lineAttribute(flp, attribute, *expr.a);
    if (info.typep->isCharacter()) {
        return lowerCharacterAttr(flp, expr, attribute, *info.typep);
    }
    if (info.typep->kind == VType::ENUM) {
        return lowerEnumAttr(flp, expr, attribute, *info.typep);
    }
    const bool indexRange = isIndexRangeAttribute(attribute);
    if (indexRange) {
        // The bracketed index selects one index range of the prefix, not a value argument
        const VType* const levelp = indexRangeLevel(expr, *info.typep);
        if (!levelp) {
            unsupportedError(flp, "index of attribute '" + attribute + "'");
            return nullptr;
        }
        info.typep = levelp;
        if (levelp->varies()) return lowerTextAttr(expr, VType{*levelp});
    }
    if (!expr.args.empty() && !indexRange) {
        return lowerAttrWithArgs(flp, expr, attribute, *info.typep);
    }
    if (info.typep->indexp && attribute != "length" && attribute != "ascending") {
        const VType& type = *info.typep;
        return makeEnumConst(flp, *type.indexp,
                             attribute == "low"    ? type.staticLow()
                             : attribute == "high" ? type.staticHigh()
                             : attribute == "left" ? type.staticLeft()
                                                   : type.staticRight());
    }
    return lowerRangeAttr(flp, attribute, *info.typep);
}

//! Slice elements hi..lo (inclusive) out of an array-typed value; none if hi < lo. One against the
//! direction of the array is an error where it runs, so its value does not matter.
AstNodeExpr* Lowering::sliceOf(FileLine* flp, AstNodeExpr* basep, const VType& baseType,
                               const VType& range) {
    const int elemWidth = baseType.elemWidth;
    const bool ascending = range.ascending;
    // The bounds of a null slice need not be in the array (IEEE 1076-2008 8.5)
    if (!range.rangeLength() || !elemWidth) {
        basep->deleteTree();
        return makeNullArray(flp, nullArrayDType(flp, baseType.kwd, baseType.signing));
    }
    VType place = range;
    if (!rebaseRange(baseType, place)) {
        // Where the slice is in the array is only known at run time
        const bool places = range.hasBounds() && baseType.hasBounds();
        if (ascending != baseType.ascending || !places) {
            unsupportedError(flp, places
                                      ? "slice against the array direction with non-static bounds"
                                      : "slice by a range whose bounds are not static");
            basep->deleteTree();
            return nullptr;
        }
        AstNodeExpr* const lsbp = elementOffset(flp, makeIndex(flp, range.right()), baseType);
        const int width = static_cast<int>(range.rangeLength()) * elemWidth;
        AstSel* const selp = new AstSel{flp, basep, lsbp, width};
        selp->dtypep(findVectorWidth(flp, baseType.kwd, baseType.signing, selp->widthConst()));
        return selp;
    }
    // Element offsets from the least significant end; the higher index is not
    // necessarily the more significant element for an ascending array
    const int offsetHi = baseType.indexOffset(place.high());
    const int offsetLo = baseType.indexOffset(place.low());
    const int offset = std::min(offsetHi, offsetLo) * elemWidth;
    const int count = static_cast<int>(place.rangeLength());
    const int width = count * elemWidth;
    if (offset < 0 || offset + width > baseType.width) {
        flp->v3error("VHDL: slice is out of range of the array.");
        basep->deleteTree();
        return nullptr;
    }
    AstNodeExpr* slicep = new AstSel{flp, basep, offset, width};
    VType sliceType;
    if (baseType.kind == VType::ARRAY) {
        sliceType = baseType;
        sliceType.width = width;
        sliceType.dtp = findVectorWidth(flp, baseType.kwd, baseType.signing, width);
    } else {
        sliceType = vectorType(flp, baseType.kwd, baseType.signing, width);
    }
    slicep->dtypep(sliceType.dtp);
    return slicep;
}

Lowering::AliasScope::AliasScope(const Lowering& lowering, const Object& alias)
    : m_lowering{const_cast<Lowering&>(lowering)}
    , m_saved{m_lowering.saveScope()} {
    if (!alias.unitp || alias.unitp == lowering.m_unitp) return;
    m_lowering.restoreScope(lowering.packageScope(alias.unitp));
}

Lowering::AliasScope::~AliasScope() { m_lowering.restoreScope(m_saved); }

//! An alias takes the index bounds its mark declares, or those of its object where the mark leaves
//! them open; the bits come from the designator. Without its mark, one whose bounds are not known
//! has those of the designator where it is used.
void Lowering::registerAlias(const AliasDecl& alias) {
    if (!alias.designator) return;
    if (alias.hasSignature || !alias.declp->isObject())
        return;  // Its uses are bound to its target
    const Expr& designator = *alias.designator;
    const TypeSpec& mark = alias.mark;
    Object info;
    info.kind = Object::ALIAS;
    info.designatorp = &designator;
    VType object;
    bool known = false;
    if (designator.kind == Expr::EXTERNAL) {
        known = resolveType(*designator.typeSpec, object);
    } else if (mark.isGiven()) {
        known = typeOfDesignator(designator, object);
    }
    known = known && object.isConstrained();
    if (!mark.isGiven()) {
        // The subtype of an external name is its declared type, which a field or index of the
        // alias needs
        info.typed = known;
        if (known) info.type = object;
    } else if (resolveOpenType(mark, known ? &object : nullptr, info.type)) {
        if (info.type.isConstrained()) {
            info.typed = true;
            if (known) checkAlias(alias, info.type, object);
        } else {
            unsupportedError(mark.flp, "unconstrained type '" + mark.mark + "'");
        }
    }
    declareObject(alias.declp, std::move(info));
}

//! Report an alias whose subtype does not have an element for each of its object. `object` is the
//! type of that. Neither the declaration nor this looks at values: a constant may not have one
//! yet.
void Lowering::checkAlias(const AliasDecl& alias, const VType& type, const VType& object) {
    UASSERT_OBJ(type.basep == object.basep, alias.flp, "Alias without the type of its object");
    if (!checkVarying(alias.flp, type, object, "object of alias '" + alias.spelling + "'")
        || m_maybeDead || sameShape(type, object)) {
        return;
    }
    m_designp->lengthErrors.push_back(
        {m_modp, alias.flp,
         "VHDL: alias '" + alias.spelling
             + "' does not have the length of its object (IEEE 1076-2008 6.6.2)."});
}

//! Register the aliases of a declarative part from the one at `next` that come before `flp`, or
//! all if that is null. Whether there are any. An alias may take its type from an object declared
//! before it, and a later declaration may use the alias.
//! Lower a use of an alias by lowering the designator it renames
AstNodeExpr* Lowering::lowerAlias(const Object& alias, bool write, WholeValue* wholep) {
    const Object info = alias;  // The table may change
    const AliasScope scope{*this, info};
    AstNodeExpr* const resultp = lowerDesignator(*info.designatorp, write, wholep);
    if (!resultp || !info.typed || !info.type.dtp) return resultp;
    VType object;
    if (valueWidth(resultp) != info.type.width
        && !(typeOfDesignator(*info.designatorp, object) && object.isConstrained())) {
        // checkAlias did not know the length, as the object depends on a run-time value
        info.designatorp->flp->v3error(
            "VHDL: this does not have the length of the alias (IEEE 1076-2008 6.6.2).");
    }
    resultp->dtypep(info.type.dtp);
    return resultp;
}

AstNodeExpr* Lowering::lowerSelectedExpr(const Expr& expr) {
    FileLine* const flp = expr.flp;
    if (!expr.a) {
        unsupportedError(flp, "selected name without a prefix");
        return nullptr;
    }
    VType prefixType;
    if (!typeOfPrefix(*expr.a, prefixType) || prefixType.kind != VType::RECORD) {
        unsupportedError(flp, "selected name '" + expr.spelling + "'");
        return nullptr;
    }
    const int position = prefixType.indexOf(expr.text);
    UASSERT_OBJ(position >= 0, flp, "Name of an element that the record does not have");
    const VField& field = prefixType.fields[static_cast<std::size_t>(position)];
    // The name of a variable or a constant, or a part of one
    const bool named = expr.a->kind == Expr::NAME || expr.a->kind == Expr::INDEX
                       || expr.a->kind == Expr::SELECTED;
    WholeValue whole;
    AstNodeExpr* const basep
        = named ? lowerDesignator(*expr.a, false, &whole) : lowerExpr(*expr.a, nullptr);
    if (!basep) return nullptr;
    if (!field.type->dtp) {
        unsupportedError(flp, "record element of an unconstrained array type");
        basep->deleteTree();
        return nullptr;
    }
    AstSel* const selp = new AstSel{flp, basep, field.offset, field.width};
    return readPart(expr, packedElementValue(flp, selp, *field.type), whole);
}

//! Value of a lowered expression that has no run-time input, or null when one operand is
//! not known. The expression is left as it is, so a caller that needs a value keeps the
//! run-time form. This is the frontend's own fold: VHDL is lowered while
//! V3Global::readFiles holds the user4 slot V3Const claims, and a nested claim aborts.
AstConst* Lowering::foldStatic(AstNodeExpr* exprp) {
    if (!exprp) return nullptr;
    const auto result = [&](const V3Number& num) {
        AstConst* const constp = new AstConst{exprp->fileline(), num};
        constp->dtypep(exprp->dtypep());
        // A later read of the constant takes its sign from the number
        constp->num().isSigned(exprp->dtypep() && exprp->dtypep()->isSigned());
        return constp;
    };
    if (AstConst* const constp = VN_CAST(exprp, Const)) { return constp->cloneTree(false); }
    // See makeNow
    if (VN_IS(exprp, TimeImport)) return nullptr;
    V3Number lhs{exprp, 1};
    V3Number rhs{exprp, 1};
    const auto operand = [&](AstNodeExpr* operandp, V3Number& out) {
        AstConst* const constp = foldStatic(operandp);
        if (!constp) return false;
        out = constp->num();
        constp->deleteTree();
        return true;
    };
    if (AstNodeUniop* const nodep = VN_CAST(exprp, NodeUniop)) {
        if (!operand(nodep->lhsp(), lhs)) return nullptr;
        V3Number num{nodep, nodep->width()};
        nodep->numberOperate(num, lhs);
        return result(num);
    }
    if (AstNodeBiop* const nodep = VN_CAST(exprp, NodeBiop)) {
        // First the one that is no chain: that is the right one of an operator, and the left one,
        // a variable, of an index
        const bool leftFirst = !nodep->lhsp()->op1p();
        if (leftFirst && !operand(nodep->lhsp(), lhs)) return nullptr;
        if (!operand(nodep->rhsp(), rhs)) return nullptr;
        if (!leftFirst && !operand(nodep->lhsp(), lhs)) return nullptr;
        V3Number num{nodep, nodep->width()};
        nodep->numberOperate(num, lhs, rhs);
        return result(num);
    }
    if (AstCond* const nodep = VN_CAST(exprp, Cond)) {
        // A condition that is known picks the arm, as the run-time form would
        AstConst* const testp = foldStatic(nodep->condp());
        if (!testp) return nullptr;
        const bool taken = testp->num().isTrue();
        testp->deleteTree();
        return foldStatic(taken ? nodep->thenp() : nodep->elsep());
    }
    if (AstSel* const nodep = VN_CAST(exprp, Sel)) {
        AstConst* const basep = foldStatic(nodep->fromp());
        AstConst* const lsbp = foldStatic(nodep->lsbp());
        if (!basep || !lsbp) {
            if (basep) basep->deleteTree();
            if (lsbp) lsbp->deleteTree();
            return nullptr;
        }
        const int lsb = lsbp->num().toSInt();
        lsbp->deleteTree();
        V3Number num{nodep, nodep->width()};
        num.opSel(basep->num(), lsb + nodep->widthConst() - 1, lsb);
        basep->deleteTree();
        return result(num);
    }
    return nullptr;
}
AstNodeExpr* Lowering::repeatValue(FileLine* flp, AstNodeExpr* valuep, int count,
                                   AstNodeDType* dtp) {
    if (count <= 1) {
        if (dtp) valuep->dtypep(dtp);
        return valuep;
    }
    if (AstConst* const constp = VN_CAST(valuep, Const)) {
        // A constant aggregate is one value, not a chain of concatenations. Copy
        // directly: V3Number::opRepl warns above --replication-limit, which does not
        // apply to an aggregate.
        V3Number num{flp, constp->width() * count, 0u};
        for (int i = 0; i < count; ++i) {
            num.opSelInto(constp->num(), i * constp->width(), constp->width());
        }
        AstConst* const resultp = new AstConst{flp, num};
        resultp->dtypep(dtp);
        valuep->deleteTree();
        return resultp;
    }
    // V3Width warns on a replication above --replication-limit, which is a heuristic
    // for hand-written RTL; an aggregate legitimately repeats many times. Chunk it,
    // and combine the chunks in a balanced tree.
    const int limit = v3Global.opt.replicationLimit();
    const int chunkSize = limit > 0 ? std::min(limit, count) : count;
    std::vector<AstNodeExpr*> parts;
    for (int remaining = count; remaining > 0;) {
        const int n = std::min(chunkSize, remaining);
        AstNodeExpr* const srcp = parts.empty() ? valuep : valuep->cloneTree(false);
        parts.push_back(new AstReplicate{flp, srcp, static_cast<uint32_t>(n)});
        remaining -= n;
    }
    while (parts.size() > 1) {
        std::vector<AstNodeExpr*> next;
        for (std::size_t i = 0; i + 1 < parts.size(); i += 2) {
            next.push_back(new AstConcat{flp, parts[i], parts[i + 1]});
        }
        if (parts.size() % 2) next.push_back(parts.back());
        parts = std::move(next);
    }
    parts.front()->dtypep(dtp);
    return parts.front();
}

bool Lowering::collectRecordAggregateSegments(FileLine* flp, const Expr& expr, const VType& type,
                                              std::vector<AggregateSegment>& segments,
                                              const Expr*& othersValuep) {
    if (expr.kind == Expr::AGG_POSITIONAL) {
        // Positional association fills record elements in declaration order
        UASSERT_OBJ(expr.args.size() == type.fields.size(), flp,
                    "Record aggregate without one value for each element");
        for (size_t i = 0; i < expr.args.size(); ++i) {
            AggregateSegment segment;
            segment.offset = type.fields[i].offset;
            segment.width = type.fields[i].width;
            segment.exprp = expr.args[i].get();
            segments.push_back(segment);
        }
    } else {
        // Named association: each choice names one record element, or is `others`
        for (size_t i = 0; i < expr.args.size(); ++i) {
            for (const ExprP& choicep : expr.choices[i]) {
                if (choicep->kind == Expr::NAME && choicep->text == "others") {
                    othersValuep = expr.args[i].get();
                    continue;
                }
                UASSERT_OBJ(choicep->kind == Expr::NAME, flp,
                            "Choice of a record aggregate that is not a name");
                const int position = type.indexOf(choicep->text);
                UASSERT_OBJ(position >= 0, flp,
                            "Choice of a record aggregate that is not an element");
                const VField& field = type.fields[static_cast<std::size_t>(position)];
                AggregateSegment segment;
                segment.offset = field.offset;
                segment.width = field.width;
                segment.exprp = expr.args[i].get();
                segments.push_back(segment);
            }
        }
    }
    return true;
}

bool Lowering::collectArrayAggregateSegments(FileLine* flp, const Expr& expr, const VType& type,
                                             std::vector<AggregateSegment>& segments,
                                             const Expr*& othersValuep) {
    const int elemWidth = type.elemWidth;
    int64_t position = 0;  // Elements the positional associations have filled so far
    // A choice is a position in the index type, or relative to bounds only known at run time
    const auto choiceIndex = [&](const Expr& choice, VBound& index) {
        if (!type.hasStaticBounds()) return indexIn(type, choice, index);
        int64_t value = 0;
        if (!indexPosition(choice, type.indexp.get(), value)) return false;
        index = VBound{value};
        return true;
    };
    const auto refuseRange = [&](const Expr& range) {
        explainVarying(&range);
        unsupportedError(flp, "non-static aggregate choice range");
        return false;
    };
    for (size_t i = 0; i < expr.args.size(); ++i) {
        const std::vector<ExprP>& choiceList = expr.choices[i];
        if (choiceList.size() == 1 && choiceList.front()->kind == Expr::NAME
            && choiceList.front()->text == "others") {
            othersValuep = expr.args[i].get();
            continue;
        }
        const Expr& value = *expr.args[i];
        const bool part = isArrayPart(value);
        // Elements from an offset on, the least significant one being 0
        const auto addElements = [&](int offset, int count) {
            if (!count) return;  // A null array
            // An expression of the element type is evaluated for each element (IEEE 1076-2008
            // 9.3.3.3), from the left
            const int step = count > 1 && !part && hasEffects(value) ? 1 : count;
            for (int at = count - step; at >= 0; at -= step) {
                AggregateSegment segment;
                segment.offset = (offset + at) * elemWidth;
                segment.width = step * elemWidth;
                segment.exprp = &value;
                segment.part = part;
                segments.push_back(segment);
            }
        };
        const auto addRange = [&](const VType& range) {
            if (!range.rangeLength()) return;
            const int left = type.indexOffset(range.left());
            const int right = type.indexOffset(range.right());
            addElements(std::min(left, right), std::abs(left - right) + 1);
        };
        if (choiceList.empty()) {
            int64_t count = 0;
            if (!associatedLength(value, count)) return false;
            position += count;
            addElements(static_cast<int>(type.length() - position), static_cast<int>(count));
            continue;
        }
        for (const ExprP& choicep : choiceList) {
            if (choicep->kind == Expr::SLICE && !choicep->a && !type.hasStaticBounds()) {
                VBound left{0};
                VBound right{0};
                if (!choiceIndex(*choicep->b, left) || !choiceIndex(*choicep->c, right)) {
                    return refuseRange(*choicep);
                }
                VType range;
                range.setBounds(left.offset(), right.offset(), choicep->text == "to",
                                left.originp());
                addRange(range);
                continue;
            }
            if (isRange(*choicep)) {
                VType range;
                if (!choiceRange(*choicep, type.indexp.get(), range)
                    || !rebaseRange(type, range)) {
                    return refuseRange(*choicep);
                }
                addRange(range);
                continue;
            }
            VBound index{0};
            if (!choiceIndex(*choicep, index)) {
                unsupportedError(flp, "non-static aggregate choice");
                return false;
            }
            addElements(type.indexOffset(index), 1);
        }
    }
    return true;
}

void Lowering::sortSegments(std::vector<AggregateSegment>& segments) {
    std::sort(
        segments.begin(), segments.end(),
        [](const AggregateSegment& l, const AggregateSegment& r) { return l.offset < r.offset; });
}

void Lowering::fillAggregateOthers(const VType& type, std::vector<AggregateSegment>& segments,
                                   const Expr* othersValuep) {
    // Fill the elements no association names: a record fills whole fields, an array
    // element-sized pieces
    if (type.kind == VType::RECORD && othersValuep) {
        for (const VField& field : type.fields.data()) {
            const bool covered
                = std::any_of(segments.begin(), segments.end(), [&](const AggregateSegment& seg) {
                      return field.offset >= seg.offset && field.offset < seg.offset + seg.width;
                  });
            if (covered) continue;
            AggregateSegment segment;
            segment.offset = field.offset;
            segment.width = field.width;
            segment.exprp = othersValuep;
            segments.push_back(segment);
        }
    }
    // Without `others`, every element must be covered by an association
    if (type.kind == VType::RECORD || !othersValuep) return;
    const int elemSpan = std::max(1, type.elemWidth);
    sortSegments(segments);
    std::vector<AggregateSegment> others;
    const bool each = hasEffects(*othersValuep);  // It is evaluated for each element
    const auto fill = [&](int offset, int end) {
        const int step = each ? elemSpan : end - offset;
        for (; offset < end; offset += step) {
            AggregateSegment segment;
            segment.offset = offset;
            segment.width = step;
            segment.exprp = othersValuep;
            others.push_back(segment);
        }
    };
    int covered = 0;
    for (const AggregateSegment& segment : segments) {
        fill(covered, segment.offset);
        covered = std::max(covered, segment.offset + segment.width);
    }
    fill(covered, type.width);
    segments.insert(segments.end(), others.begin(), others.end());
}

bool Lowering::verifyAggregateCoverage(FileLine* flp, const VType& type,
                                       std::vector<AggregateSegment>& segments) {
    // The association must cover the whole type exactly once
    sortSegments(segments);
    int covered = 0;
    for (const AggregateSegment& segment : segments) {
        if (segment.offset != covered) {
            unsupportedError(flp, "aggregate that does not cover every element");
            return false;
        }
        covered += segment.width;
    }
    if (covered != type.width) {
        unsupportedError(flp, "aggregate that does not cover every element");
        return false;
    }
    return true;
}

AstNodeExpr* Lowering::lowerAggregateSegment(FileLine* flp, const VType& type,
                                             const AggregateSegment& segment) {
    const Expr& value = *segment.exprp;
    if (segment.part) {
        VType part = type;
        part.setBounds(type.indexLeft, type.indexAscending, segment.width / type.elemWidth);
        part.width = segment.width;
        part.dtp = rangeDType(flp, part);
        AstNodeExpr* const valuep = lowerExpr(value, &part);
        if (!valuep) return nullptr;
        if (valueWidth(valuep) != segment.width) {
            flp->v3error("VHDL: aggregate element does not have the length of its choice range"
                         " (IEEE 1076-2008 9.3.3.3).");
            valuep->deleteTree();
            return nullptr;
        }
        return resizeExpr(valuep, part, flp);
    }
    VType elem;
    if (type.kind == VType::RECORD) {
        const std::vector<VField>& fields = type.fields.data();
        const auto it = std::find_if(fields.begin(), fields.end(), [&](const VField& field) {
            return field.offset == segment.offset && field.width == segment.width;
        });
        elem = *it->type;
    } else {
        elem = elementType(type, flp);
    }
    AstNodeExpr* const valuep = elem.kind == VType::REAL
                                    ? lowerRealElement(value, elem)
                                    : lowerValue(value, elem, "aggregate element");
    if (!valuep || segment.width == elem.width) return valuep;
    return repeatValue(flp, valuep, segment.width / elem.width,
                       findVectorWidth(flp, type.kwd, type.signing, segment.width));
}

AstNodeExpr* Lowering::assembleAggregate(FileLine* flp, const VType& type,
                                         const std::vector<AggregateSegment>& segments) {
    // Assemble from the leftmost segment, which is the most significant one. Constants next to
    // each other become one, which is written once: joining them two by two takes quadratic time.
    AstNodeExpr* resultp = nullptr;
    const auto append = [&](AstNodeExpr* valuep) {
        resultp
            = resultp ? static_cast<AstNodeExpr*>(new AstConcat{flp, resultp, valuep}) : valuep;
    };
    std::unique_ptr<V3Number> nump;  // Holds the constants, at their places
    AstConst* firstp = nullptr;  // The only constant that waits, if there is one
    int end = 0;  // Where the constants that wait end, or 0 without any
    int begin = 0;  // Where they begin
    const auto store = [&](AstConst* constp, int offset) {
        nump->opSelInto(constp->num(), offset, constp->width());
        constp->deleteTree();
    };
    const auto flush = [&]() {
        if (!end) return;
        if (firstp) {
            append(firstp);
        } else {
            V3Number num{flp, end - begin, 0u};
            num.opSel(*nump, end - 1, begin);
            append(new AstConst{flp, num});
        }
        firstp = nullptr;
        end = 0;
    };
    for (std::size_t i = segments.size(); i-- > 0;) {
        const AggregateSegment& segment = segments[i];
        AstNodeExpr* const valuep = lowerAggregateSegment(flp, type, segment);
        if (!valuep) {
            flush();
            if (resultp) resultp->deleteTree();
            return nullptr;
        }
        AstConst* const constp = VN_CAST(valuep, Const);
        if (!constp) {
            flush();
            append(valuep);
            continue;
        }
        if (!end) {
            firstp = constp;
            end = segment.offset + segment.width;
        } else {
            if (!nump) nump.reset(new V3Number{flp, type.width, 0u});
            if (firstp) store(firstp, begin);
            firstp = nullptr;
            store(constp, segment.offset);
        }
        begin = segment.offset;
    }
    flush();
    resultp->dtypep(type.dtp);
    return resultp;
}

AstNodeExpr* Lowering::lowerAggregate(const Expr& expr, const VType& type) {
    AstNodeExpr* const nodep = lowerAggregateValue(expr, type);
    // typeOfLowered sees only the packed dtype, so keep the structure for it
    if (nodep) m_exprTypes[expr.serial] = LoweredType{nodep, type};
    return nodep;
}

AstNodeExpr* Lowering::lowerAggregateValue(const Expr& expr, const VType& type) {
    FileLine* const flp = expr.flp;
    if (!type.isVector() && type.kind != VType::RECORD) {
        unsupportedError(flp, "aggregate for a non-composite type");
        return nullptr;
    }
    std::vector<AggregateSegment> segments;
    const Expr* othersValuep = nullptr;  // Value of an `others` association
    if (type.kind == VType::RECORD) {
        if (!collectRecordAggregateSegments(flp, expr, type, segments, othersValuep))
            return nullptr;
    } else {
        if (!collectArrayAggregateSegments(flp, expr, type, segments, othersValuep))
            return nullptr;
    }
    fillAggregateOthers(type, segments, othersValuep);
    // A null element has no bits to give a value
    segments.erase(
        std::remove_if(segments.begin(), segments.end(),
                       [](const AggregateSegment& segment) { return segment.width == 0; }),
        segments.end());
    if (!verifyAggregateCoverage(flp, type, segments)) return nullptr;
    if (segments.empty()) return makeNullArray(flp, type.dtp);
    return assembleAggregate(flp, type, segments);
}

//! Whether a lowered value has a '-' at a place that is known, or another metavalue
bool Lowering::passesDontCare(const AstNodeExpr* nodep) const {
    return passesOn(nodep, [&](const AstNode* partp) {
        if (const AstVarRef* const refp = VN_CAST(partp, VarRef)) {
            return m_designp->dontCareps.count(refp->varp()) != 0;
        }
        const AstConst* const constp = VN_CAST(partp, Const);
        return constp && constp->num().isAnyXZ();
    });
}

//! Whether an operand may hold a '-' that elaboration does not know, as a signal or a variable has
//! lost it
bool Lowering::mayBeDontCare(const Expr& expr, const AstNodeExpr* nodep) const {
    if (!(m_designp->metavalues->of(expr) & Metavalues::DONT_CARE)) return false;
    const auto lost = [&](const AstVarRef* const refp) {
        if (m_designp->dontCareps.count(refp->varp())) return false;
        const auto it = m_designp->declarationps.find(refp->varp());
        return it == m_designp->declarationps.end()
               || (it->second && (m_designp->metavalues->of(*it->second) & Metavalues::DONT_CARE));
    };
    return passesOn(nodep, [&](const AstNode* partp) {
        if (VN_IS(partp, Const)) return false;
        if (const AstVarRef* const refp = VN_CAST(partp, VarRef)) return lost(refp);
        if (!VN_IS(partp, NodeUniop) && !VN_IS(partp, NodeBiop)) {
            return partp->exists([](const AstParseRef*) { return true; });
        }
        // Such as a rotation, which moves the elements by shifts and an "or"
        return partp->exists([&](const AstNodeExpr* const nodep) {
            if (const AstVarRef* const refp = VN_CAST(nodep, VarRef)) {
                return m_designp->dontCareps.count(refp->varp()) || lost(refp);
            }
            const AstConst* const constp = VN_CAST(nodep, Const);
            return constp && constp->num().isAnyX();
        });
    });
}

//! False after a message if an operand of `?<` or a similar operator has a '-', where it has no
//! result. One that a signal may hold is a don't-care.
bool Lowering::orderKnown(const Expr& expr, const AstNodeExpr* nodep) const {
    if (!passesDontCare(nodep)) return true;
    unsupportedError(expr.flp, "matching relational operator with a don't-care operand");
    return false;
}

//! Whether elaboration knows where an operand of a matching operator has a '-', so that it can be
//! the pattern
bool Lowering::isPattern(const Expr& expr, const AstNodeExpr* nodep) const {
    return VN_IS(nodep, Const) || (passesDontCare(nodep) && !mayBeDontCare(expr, nodep));
}

//! Which positions of an operand of a matching operator are '-' (IEEE 1076-2008 9.2.3), null if
//! none is, and which are 'U', 'X', 'W' or 'Z'. False after a message if that is not known.
bool Lowering::dontCares(const Expr& expr, AstNodeExpr* nodep, AstNodeExpr*& maskp,
                         AstNodeExpr*& unknownp) {
    maskp = nullptr;
    unknownp = nullptr;
    if (!passesDontCare(nodep)) return true;
    const uint8_t held = m_designp->metavalues->of(expr);
    if (held != Metavalues::DONT_CARE && held != Metavalues::UNKNOWN) {
        unsupportedError(expr.flp,
                         held ? "matching with a value that has both '-' and 'U', 'X', 'W' or 'Z'"
                              : "matching with a metavalue that comes from an operator or"
                                " an object without a value");
        return false;
    }
    (held == Metavalues::DONT_CARE ? maskp : unknownp) = maskOf(nodep, 'x', m_designp->dontCareps);
    return true;
}

//! Whether two values match (IEEE 1076-2008 9.2.3). Takes the operands of `expr`, once lowered.
AstNodeExpr* Lowering::lowerMatching(const Expr& expr, AstNodeExpr* lp, AstNodeExpr* rp,
                                     const VType& type) {
    FileLine* const flp = expr.flp;
    AstNodeDType* const dtp = type.dtp;
    const bool function = expr.kind == Expr::CALL;
    AstNodeExpr* maskp = nullptr;  // The positions that match anything
    AstNodeExpr* unknownp = nullptr;  // Those that match only a '-'
    const auto drop = [&]() {
        lp->deleteTree();
        rp->deleteTree();
        if (maskp) maskp->deleteTree();
        if (unknownp) unknownp->deleteTree();
    };
    const auto join = [&](AstNodeExpr*& allp, AstNodeExpr* const morep) {
        if (!morep) return;
        allp = allp ? new AstOr{flp, allp, morep} : morep;
        allp->dtypep(dtp);
    };
    const Expr* operandps[2] = {};
    for (AstNodeExpr** const nodepp : {&lp, &rp}) {
        const std::size_t place = nodepp == &rp;
        const Expr& operand = function ? *expr.args[place] : place ? *expr.b : *expr.a;
        if (AstConst* const constp = foldStatic(*nodepp)) {
            (*nodepp)->deleteTree();
            *nodepp = constp;
        }
        *nodepp = resizeExpr(*nodepp, type, flp);
        operandps[place] = &operand;
    }
    // If one operand is the pattern, a '-' in the other one is a don't-care of the data
    if (!isPattern(*operandps[0], lp) && !isPattern(*operandps[1], rp)
        && (mayBeDontCare(*operandps[0], lp) || mayBeDontCare(*operandps[1], rp))) {
        unsupportedError(flp, "matching with a value that may hold '-' at run time");
        drop();
        return nullptr;
    }
    for (AstNodeExpr* const nodep : {lp, rp}) {
        AstNodeExpr* ownp = nullptr;
        AstNodeExpr* ownUnknownp = nullptr;
        if (!dontCares(*operandps[nodep == rp], nodep, ownp, ownUnknownp)) {
            drop();
            return nullptr;
        }
        join(maskp, ownp);
        join(unknownp, ownUnknownp);
    }
    if (unknownp && (astHasZ(lp) || astHasZ(rp))) warnNeverHighZ(flp);
    if (unknownp && !function && !expr.implied) {
        // The operator gives 'X', but std_match and a choice of `case?` just do not match
        unsupportedError(flp, "matching with a value that has 'U', 'X', 'W' or 'Z'");
        drop();
        return nullptr;
    }
    if (unknownp && !maskp) {
        maskp = new AstConst{flp, V3Number{flp, type.width, 0u}};
        maskp->dtypep(dtp);
    }
    if (!maskp) {
        AstNodeExpr* const matchp = new AstEqCase{flp, lp, rp};
        matchp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        return matchp;
    }
    AstNodeExpr* keepp = new AstNot{flp, maskp};
    keepp->dtypep(dtp);
    if (AstConst* const constp = foldStatic(keepp)) {
        if (constp->num().isEqZero()) {  // The pattern matches any value
            constp->deleteTree();
            maskp = keepp;
            drop();
            return bitConst(flp, '1');
        }
        keepp->deleteTree();
        keepp = constp;
    }
    // The masks tell which bits these are
    clearBits(lp, 'x');
    clearBits(rp, 'x');
    AstNodeExpr* differp = new AstXor{flp, lp, rp};
    differp->dtypep(dtp);
    join(differp, unknownp);
    AstNodeExpr* const andp = new AstAnd{flp, differp, keepp};
    andp->dtypep(dtp);
    AstConst* const zerop = new AstConst{flp, V3Number{flp, type.width, 0u}};
    zerop->dtypep(dtp);
    AstNodeExpr* const matchp = new AstEqCase{flp, andp, zerop};
    matchp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
    return matchp;
}

//! Whether a conditional assignment is gated by a clock edge

}  // namespace vhdlnative
