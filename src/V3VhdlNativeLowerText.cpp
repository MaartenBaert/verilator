// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend lowering: text whose length varies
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
// The text of a value, such as `integer'image(n)`, and strings of which elaboration only knows the
// longest length. Such a string has room for the longest one: the characters come first, and the
// places after the last one have NUL. So two equal texts are stored the same way, and the length
// follows from the value. Whether a length varies is a property of the type, VType::varies.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlNativeLowerImpl.h"

#include <algorithm>

namespace vhdlnative {

static AstNodeExpr* typed(AstNodeExpr* nodep, AstNodeDType* dtp) {
    nodep->dtypep(dtp);
    return nodep;
}

//! The length of the shortest and of the longest text of the values of a scalar type
static std::pair<int, int> textLengths(const VType& type) {
    if (type.isBoolean()) return {4, 5};
    if (type.isCharacter()) return {2, 4};
    if (type.kind == VType::ENUM) {
        std::pair<int, int> lengths{INT_MAX, 0};
        for (const std::string& literal : type.literals.data()) {
            const int length = static_cast<int>(literal.size());
            lengths = {std::min(lengths.first, length), std::max(lengths.second, length)};
        }
        return lengths;
    }
    if (!type.isInt()) return {3, 3};  // A bit or a std_ulogic, as '0'
    if (type.isPhysical()) {
        const int unit = static_cast<int>(unitSuffix(type).size());
        return {1 + unit, 20 + unit};
    }
    // The argument may have any value of the base type. A variable of a subtype may too, as its
    // range is not checked when it runs.
    return {1, static_cast<int>(std::to_string(INT_MIN).size())};
}

//! The longest text that a format of realTextFormat gives
static int realTextLength(const std::string& format, int64_t unit) {
    if (unit % 60) return 24 + static_cast<int>(format.size() - format.find(' '));  // See timeText
    std::size_t pos = format.find_first_of("123456789.");
    const auto number = [&]() {
        int value = 0;
        while (pos < format.size() && std::isdigit(static_cast<unsigned char>(format[pos]))) {
            value = std::min(value * 10 + (format[pos++] - '0'), 1 << 16);
        }
        return value;
    };
    if (pos == std::string::npos) pos = format.size();
    const int width = number();
    int digits = 6;
    if (pos < format.size() && format[pos] == '.') {
        ++pos;
        digits = number();
    }
    const std::size_t conversion = format.find_first_of("efg");
    // The largest number has 309 digits. An exponent is like "e-308".
    const int longest = digits + (format[conversion] == 'f' ? 311 : 8);
    return std::max(width, longest) + static_cast<int>(format.size() - conversion - 1);
}

//! Append the format and the argument that print the value of a scalar type, except a real, as its
//! 'image. Takes the value. False if the type is not supported.
bool Lowering::appendScalarText(FileLine* flp, const VType& type, AstNodeExpr* valuep,
                                std::string& fmt, AstNodeExpr*& argsp) {
    // The value as written: the decimal of an integer, the literal of a Boolean, enumeration,
    // logic or character value, IEEE 1076-2008 16.2.2
    const auto add = [&](const std::string& text, AstNodeExpr* argp) {
        fmt += text;
        argsp = AstNode::addNext<AstNodeExpr, AstNodeExpr>(argsp, argp);
        return true;
    };
    if (type.kind == VType::INT) return add("%0d" + unitSuffix(type), valuep);
    if (type.kind == VType::ENUM || type.isCharacter()) {
        return add("%s", lowerEnumImage(flp, valuep, type));
    }
    if ((type.kind != VType::LOGIC && type.kind != VType::BIT) || type.width != 1) {
        valuep->deleteTree();
        return false;
    }
    // A one-bit logic value images as its literal in apostrophes, a Boolean as its name
    const bool boolean = type.isBoolean();
    AstConst* const constp = boolean ? nullptr : foldStatic(valuep);
    if (constp) {
        valuep->deleteTree();
        fmt += "'" + logicTextOfConst(constp) + "'";
        constp->deleteTree();
        return true;
    }
    const auto textOf = [&](const char* text) -> AstNodeExpr* {
        return typed(new AstCvtPackString{flp, makeStringConst(flp, text)},
                     findBasic(flp, VBasicDTypeKwd::STRING));
    };
    AstNodeExpr* const truep = textOf(boolean ? "true" : "'1'");
    AstNodeExpr* const falsep = textOf(boolean ? "false" : "'0'");
    AstConst* const onep = new AstConst{flp, V3Number{flp, 1, static_cast<uint32_t>(1)}};
    onep->dtypep(type.dtp);
    AstNodeExpr* const eqp = typed(new AstEqCase{flp, resizeExpr(valuep, type, flp), onep},
                                   findBasic(flp, VBasicDTypeKwd::LOGIC));
    return add("%s", typed(new AstCond{flp, eqp, truep, falsep}, truep->dtypep()));
}

//! A text that elaboration knows
AstNodeExpr* Lowering::knownText(const Expr& expr, const std::string& text) {
    AstNodeExpr* const textp = makeStringConst(expr.flp, text);
    noteCallType(expr, textp, stringType(expr.flp, static_cast<int>(text.size())));
    return textp;
}

//! The string that a format gives with the value in `argp`, which this takes. Null for no value.
AstNodeExpr* Lowering::packText(const Expr& expr, const std::string& fmt, AstNodeExpr* argp,
                                const std::pair<int, int>& lengths) {
    FileLine* const flp = expr.flp;
    const bool alone = fmt == "%s";
    AstConst* const constp = argp ? foldStatic(argp) : nullptr;
    int64_t value = 0;
    std::string text = fmt;
    bool known = !argp;
    if (constp && alone) {
        text = constp->num().toString();
        known = true;
    } else if (constp && fmt.compare(0, 3, "%0d") == 0 && constValue(*constp, value)) {
        text = std::to_string(value) + fmt.substr(3);
        known = true;
    }
    if (constp) constp->deleteTree();
    if (known) {
        if (argp) argp->deleteTree();
        return knownText(expr, text);
    }
    AstNodeExpr* textp = alone ? argp : new AstSFormatF{flp, fmt, false, argp};
    VType type = stringType(flp, lengths.second);
    if (lengths.first == lengths.second) {
        textp = new AstNToI{flp, textp, type.dtp};
    } else {
        // The string has its last character at the right end
        const VType index = intType(flp);
        const VBound first{1};
        type.setVarying(lengths.second, &first);
        textp = holdText(textp);
        AstNodeExpr* const missingp = typed(new AstSub{flp, makeIntConst(flp, lengths.second),
                                                       new AstLenN{flp, textp->cloneTree(false)}},
                                            index.dtp);
        AstNodeExpr* const countp
            = typed(new AstMul{flp, missingp, makeIntConst(flp, 8)}, index.dtp);
        textp = typed(new AstShiftL{flp, new AstNToI{flp, textp, type.dtp}, countp, type.width},
                      type.dtp);
    }
    noteCallType(expr, textp, type);
    return textp;
}

//! `T'image(x)` as a value
AstNodeExpr* Lowering::lowerImage(const Expr& expr) {
    FileLine* const flp = expr.flp;
    VType type;
    if (expr.args.size() == 1 && expr.args[0] && formalType(specOf(*expr.a, flp), type)) {
        const Expr& value = *expr.args[0];
        std::string text;
        int64_t folded = 0;
        bool condition = false;
        if (type.isBoolean() && evalCond(value, condition)) {
            return knownText(expr, condition ? "true" : "false");
        }
        if (type.isInt() && evalInt(value, folded)) {
            return knownText(expr, std::to_string(folded) + unitSuffix(type));
        }
        if (type.kind == VType::ENUM && evalInt(value, folded) && folded >= 0
            && static_cast<size_t>(folded) < type.literals.size()) {
            return knownText(expr, type.literals[static_cast<size_t>(folded)]);
        }
        if (type.kind == VType::REAL && staticRealText(expr, text)) {
            return knownText(expr, text);
        }
        std::string fmt;
        AstNodeExpr* argp = nullptr;
        if (type.kind == VType::REAL) return lowerRealText(expr);
        AstNodeExpr* const valuep = lowerExpr(value, &type);
        if (!valuep) return nullptr;
        if (appendScalarText(flp, type, valuep, fmt, argp)) {
            return packText(expr, fmt, argp, textLengths(type));
        }
    }
    unsupportedError(flp, "attribute 'image' of this type");
    return nullptr;
}

//! The text of a real or a time in a unit, by 'image or to_string, as a value
AstNodeExpr* Lowering::lowerRealText(const Expr& expr) {
    std::string format;
    std::string fmt;
    int64_t unit = 0;
    AstNodeExpr* argp = nullptr;
    if (!realTextFormat(expr, format, unit) || !appendRealText(expr, fmt, argp) || !argp) {
        return nullptr;
    }
    return packText(expr, fmt, argp, {1, realTextLength(format, unit)});
}

//! to_string of a scalar value, which this takes, as a value
AstNodeExpr* Lowering::lowerScalarToString(const Expr& expr, AstNodeExpr* valuep) {
    FileLine* const flp = expr.flp;
    const VType type = typeOfLowered(*expr.args[0], valuep);
    const std::vector<std::string>& literals = type.literals.data();
    // A character literal is the character alone
    const bool named = std::none_of(literals.begin(), literals.end(),
                                    [](const std::string& text) { return text[0] == '\''; });
    std::string fmt;
    AstNodeExpr* argp = nullptr;
    if ((type.isInt() || type.isBoolean() || (type.kind == VType::ENUM && named))
        && appendScalarText(flp, type, valuep, fmt, argp)) {
        return packText(expr, fmt, argp, textLengths(type));
    }
    unsupportedError(flp, "'to_string' of a value of this type");
    return nullptr;
}

//! Hold a text that is read several times
AstNodeExpr* Lowering::holdText(AstNodeExpr* textp) {
    if (!m_materializeLocals || VN_IS(textp, VarRef) || VN_IS(textp, Const)) {
        return forManyReads(textp);
    }
    return m_forCheck ? holdForCheck(textp) : holdInTemp(textp->fileline(), "text", textp);
}

//! The type of a string that is one of two others, whose length then may vary
VType Lowering::joinedText(FileLine* flp, const VType& first, const VType& second) const {
    const auto left = [](const VType& type, VBound& bound) {
        if (type.varies() ? !type.hasDirection() : !type.hasStaticBounds() || !type.ascending) {
            return false;
        }
        bound = type.room().left();
        return true;
    };
    VType type = first.isNull() ? second : first;
    VBound one{0};
    VBound other{0};
    const bool same = left(first, one) && left(second, other) && one.offset() == other.offset();
    type.width = std::max(first.width, second.width);
    type.setVarying(type.width / 8, same ? &one : nullptr);
    type.dtp = findVectorWidth(flp, type.kwd, type.signing, type.width);
    return type;
}

//! Give a string the room of a longer one: NULs after its last character
AstNodeExpr* Lowering::padText(AstNodeExpr* textp, const VType& to, FileLine* flp) const {
    const int missing = to.width - valueWidth(textp);
    UASSERT_OBJ(missing >= 0, textp, "No room for the longest length of a string");
    AstConst* const padp = new AstConst{flp, V3Number{flp, std::max(missing, 1), 0}};
    AstNodeExpr* resultp = padp;
    if (!missing) {
        padp->deleteTree();
        resultp = textp;
    } else if (isNullDType(textp->dtypep())) {
        textp->deleteTree();
    } else {
        resultp = typed(new AstConcat{flp, textp, padp}, to.dtp);
        if (AstConst* const constp = foldStatic(resultp)) {
            resultp->deleteTree();
            resultp = constp;
        }
    }
    return typed(resultp, to.dtp);
}

//! The number of bits after the last character of a string of varying length, a multiple of 8
AstNodeExpr* Lowering::unusedBits(AstNodeExpr* textp) const {
    FileLine* const flp = textp->fileline();
    AstNodeDType* const intDtp = intType(flp).dtp;
    const int width = textp->width() + 1;
    AstNodeDType* const dtp
        = findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, width);
    // The place of the lowest bit that is set, or of the one in front if there is no character
    AstNodeExpr* const markedp
        = typed(new AstConcat{flp, new AstConst{flp, AstConst::BitTrue{}}, textp}, dtp);
    AstNodeExpr* const negatedp = typed(new AstNegate{flp, markedp->cloneTree(false)}, dtp);
    AstNodeExpr* const lowestp = typed(new AstAnd{flp, markedp, negatedp}, dtp);
    AstNodeExpr* const placep = typed(new AstCLog2{flp, lowestp}, intDtp);
    return typed(new AstAnd{flp, placep, makeIntConst(flp, ~7)}, intDtp);
}

//! The number of characters of a string, which this takes
AstNodeExpr* Lowering::textLength(AstNodeExpr* textp, const VType& type) {
    FileLine* const flp = textp->fileline();
    if (!type.varies()) {
        textp->deleteTree();
        return makeIntConst(flp, type.length());
    }
    AstNodeDType* const intDtp = intType(flp).dtp;
    AstNodeExpr* const missingp
        = typed(new AstShiftR{flp, unusedBits(holdText(textp)), makeIntConst(flp, 3), 32}, intDtp);
    return typed(new AstSub{flp, makeIntConst(flp, type.width / 8), missingp}, intDtp);
}

//! A string of varying length with its last character at the right end, and NULs on the left
AstNodeExpr* Lowering::rightAligned(AstNodeExpr* textp, const VType& type) {
    textp = holdText(textp);
    AstNodeExpr* const unusedp = unusedBits(textp->cloneTree(false));
    return typed(new AstShiftR{textp->fileline(), textp, unusedp, type.width}, type.dtp);
}

//! The text of a string as a string of Verilog, without what is after the last character
AstNodeExpr* Lowering::shownText(AstNodeExpr* textp, const VType& type) {
    FileLine* const flp = textp->fileline();
    if (type.varies()) textp = rightAligned(textp, type);
    return typed(new AstCvtPackString{flp, textp}, findBasic(flp, VBasicDTypeKwd::STRING));
}

//! `a & b` where the length of one varies. What follows a text of varying length moves up to its
//! last character.
AstNodeExpr* Lowering::concatTexts(FileLine* flp, VType& type, BinaryOperands& ops) {
    type.width = ops.lt.width + ops.rt.width;
    type.setVarying(type.width / 8, &type.indexLeft);
    type.dtp = findVectorWidth(flp, type.kwd, type.signing, type.width);
    if (ops.lt.isNull() || ops.rt.isNull()) {
        (ops.lt.isNull() ? ops.lp : ops.rp)->deleteTree();
        return ops.lt.isNull() ? ops.rp : ops.lp;
    }
    if (!ops.lt.varies()) return typed(new AstConcat{flp, ops.lp, ops.rp}, type.dtp);
    AstNodeExpr* const firstp = holdText(ops.lp);
    AstNodeExpr* const unusedp = unusedBits(firstp->cloneTree(false));
    AstNodeExpr* const restp = typed(new AstExtend{flp, ops.rp, type.width}, type.dtp);
    AstNodeExpr* const movedp = typed(new AstShiftL{flp, restp, unusedp, type.width}, type.dtp);
    return typed(new AstOr{flp, padText(firstp, type, flp), movedp}, type.dtp);
}

//! Make two strings, the length of one of which varies, ones that compare as the source has them,
//! with one static length. A shorter string is smaller than a longer one that begins with it, and
//! so is a NUL than a character. Only a string of fixed length can end in a NUL itself: then the
//! lengths decide, which come after the characters.
void Lowering::alignTexts(FileLine* flp, BinaryOperands& ops) {
    const auto endsInNul = [](const AstNodeExpr* textp, const VType& type) {
        const AstConst* const constp = VN_CAST(textp, Const);
        if (type.varies() || type.isNull()) return false;
        for (int bit = 0; constp && bit < 8; ++bit) {
            if (constp->num().bitIs1(bit)) return false;
        }
        return true;
    };
    const bool counts = endsInNul(ops.lp, ops.lt) || endsInNul(ops.rp, ops.rt);
    VType common = joinedText(flp, ops.lt, ops.rt);
    const auto align = [&](AstNodeExpr* textp, VType& type) {
        AstNodeExpr* lengthp = nullptr;
        if (counts) {
            textp = holdText(textp);
            lengthp = textLength(textp->cloneTree(false), type);
        }
        textp = padText(textp, common, flp);
        type = stringType(flp, common.width / 8 + (counts ? 4 : 0));
        if (!counts) return typed(textp, type.dtp);
        return typed(new AstConcat{flp, textp, lengthp}, type.dtp);
    };
    ops.lp = align(ops.lp, ops.lt);
    ops.rp = align(ops.rp, ops.rt);
}

//! `s'length` and the other attributes of the index range of a string of varying length
AstNodeExpr* Lowering::lowerTextAttr(const Expr& expr, const VType& type) {
    FileLine* const flp = expr.flp;
    const std::string& attribute = expr.text;
    if (type.hasDirection() || attribute == "length") {
        if (attribute == "ascending") return bitConst(flp, '1');
        const VBound left = type.room().left();
        if (attribute == "left" || attribute == "low") return makeIndex(flp, left);
        if (attribute == "length" || attribute == "right" || attribute == "high") {
            AstNodeExpr* const textp = lowerAnyLength(*expr.a, nullptr);
            if (!textp) return nullptr;
            AstNodeExpr* const lengthp = textLength(textp, type);
            if (attribute == "length" || left.offset() == 1) return lengthp;
            return typed(new AstAdd{flp, lengthp, makeIndex(flp, left.plus(-1))},
                         intType(flp).dtp);
        }
    }
    unsupportedError(flp, "attribute '" + attribute
                              + "' of a string whose length is only known at run time");
    return nullptr;
}

void Lowering::refuseVarying(FileLine* flp, const std::string& attribute) const {
    unsupportedError(flp, "attribute '" + attribute
                              + "' of a string whose length is only known at run time, where it"
                                " has to be static");
}

//! An error if a string of varying length goes to a place of fixed length. Whether it has that
//! length is only known when it runs.
bool Lowering::checkVarying(FileLine* flp, const VType& target, const VType& source,
                            const std::string& what) const {
    if (!source.varies() || target.varies()) return true;
    m_designp->lengthErrors.push_back({m_modp, flp,
                                       "Unsupported: VHDL " + what
                                           + " is a string whose length is only known at run time,"
                                             " and its target has a static length.",
                                       true});
    return false;
}

//! An error if the type of a value has a length that varies, where it has to be static. The type
//! gets one, to go on after the error.
void Lowering::refuseLength(FileLine* flp, VType& type) const {
    const VType fixed = type.varies() ? stringType(flp, type.width / 8) : type;
    (void)checkVarying(flp, fixed, type, "value");
    type = fixed;
}

//! Say which length in an expression that has to be static varies
void Lowering::explainVarying(const Expr* exprp) const {
    if (!exprp) return;
    (void)anyPart(*exprp, [&](const Expr& part) {
        VType type;
        if (part.kind != Expr::ATTR || !isIndexRangeAttribute(part.text) || !part.a
            || !typeOfDesignator(*part.a, type) || !type.varies()) {
            return false;
        }
        refuseVarying(part.flp, part.text);
        return true;
    });
}

}  // namespace vhdlnative
