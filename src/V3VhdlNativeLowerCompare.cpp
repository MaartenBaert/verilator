// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend: compare what the lowering chooses with the binder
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
// The lowering still finds declarations and types itself. With --debugi-V3VhdlNativeBind 1, each
// place where it finds something else than the binder gives one line. This file goes when the
// lowering follows the binder.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlNativeBind.h"
#include "V3VhdlNativeLowerImpl.h"

#include <algorithm>

namespace vhdlnative {

namespace {

//! One name for the names of one base type
std::string plainTypeName(std::string name) {
    const std::string::size_type dot = name.rfind('.');
    if (dot != std::string::npos) name = name.substr(dot + 1);
    if (name.compare(0, 11, "unresolved_") == 0) name = name.substr(11);
    if (name == "std_logic") return "std_ulogic";
    if (name == "std_logic_vector") return "std_ulogic_vector";
    if (name == "u_signed" || name == "u_unsigned" || name == "u_sfixed" || name == "u_ufixed") {
        return name.substr(2);
    }
    if (name == "natural" || name == "positive" || name == "universal_integer") return "integer";
    if (name == "universal_real") return "real";
    if (name == "delay_length") return "time";
    return name;
}

//! Whether the binder saw a generic type, or one made of it, which the lowering replaced
bool isGenericType(const TypeDef* const typep) {
    if (!typep) return false;
    if (typep->kind == TypeDef::GENERIC) return true;
    return typep->kind == TypeDef::ARRAY && isGenericType(typep->elementp);
}

//! The category of a lowered value, as an unnamed one has no other type
bool sameCategory(const VType& type, const TypeDef& def) {
    switch (type.kind) {
    case VType::LOGIC:
    case VType::BIT:
    case VType::BOOLEAN:
    case VType::ENUM: return def.kind == TypeDef::ENUM;
    case VType::INT:  // A file is a descriptor
        return def.isInteger() || def.kind == TypeDef::PHYSICAL || def.kind == TypeDef::FILE;
    case VType::REAL: return def.isReal();
    // A record, a character and a declared type are packed too
    case VType::VECTOR: return !def.isNumeric();
    case VType::ARRAY: return def.kind == TypeDef::ARRAY;
    case VType::RECORD: return def.kind == TypeDef::RECORD;
    case VType::FILE: return def.kind == TypeDef::FILE;
    case VType::LINE: return def.kind == TypeDef::ACCESS;
    }
    return false;
}

const char* kindName(const VType::Kind kind) {
    static const char* const names[] = {"logic",  "bit",  "boolean", "int",  "vector", "array",
                                        "record", "enum", "real",    "file", "line"};
    return names[kind];
}

//! A subprogram that the text of the design declares
bool isOwnSubprogram(const Declaration* const declp) {
    return declp && declp->isSubprogram() && !declp->standard;
}

}  // namespace

const Declarations* Lowering::comparing() const {
    const Declarations* const allp = m_designp->declarations.get();
    return allp && allp->traced && !Speculation::active() ? allp : nullptr;
}

void Lowering::compareName(const Expr& expr, const AstVar* varp) const {
    const Declarations* const allp = comparing();
    if (!allp || !expr.declp) return;
    const Declaration* const declp = expr.declp->targetp();
    ++allp->compared["name"];
    if (declp->isObject() && (!declp->flp || declp->flp->ascii() == varp->fileline()->ascii())) {
        return;
    }
    allp->difference("name", expr.flp,
                     "'" + expr.text + "': lowering " + varp->name() + " of "
                         + varp->fileline()->ascii() + ", binder " + declp->describe() + " of "
                         + (declp->flp ? declp->flp->ascii() : "a standard package"));
}

void Lowering::compareCall(const Expr& expr, const SubprogramDecl* subp) const {
    const Declarations* const allp = comparing();
    if (!allp || expr.role == Expr::ROLE_NONE) return;
    const Declaration* const declp = expr.declp ? expr.declp->targetp() : nullptr;
    if (declp && declp->generic) {  // The actual, which only the instance has
        ++allp->compared["generic"];
        return;
    }
    ++allp->compared["call"];
    // What the lowering makes for an alias of a predefined function
    if (subp && !subp->predefined.empty() && declp && declp->standard
        && declp->name == subp->predefined) {
        return;
    }
    if (isOwnSubprogram(declp)
            ? subp && subp->declp && (subp->declp == declp || subp->declp->flp == declp->flp)
            : !subp) {
        return;
    }
    allp->difference(
        "call", expr.flp,
        "'" + (expr.text.empty() && expr.a ? expr.a->text : expr.text) + "': lowering "
            + (!subp         ? "no own subprogram"
               : subp->declp ? subp->declp->describe() + " of " + subp->declp->flp->ascii()
                             : "unbound " + subp->name + " of " + subp->flp->ascii())
            + ", binder "
            + (declp ? declp->describe() + (declp->flp ? " of " + declp->flp->ascii() : "")
                     : "no declaration"));
}

void Lowering::compareExpr(const Expr& expr, AstNodeExpr* resultp) const {
    const Declarations* const allp = comparing();
    if (!allp || !resultp) return;
    if (expr.role == Expr::ROLE_NONE && !expr.basep) {
        ++allp->compared["unbound"];  // Made by the lowering
        return;
    }
    const auto calledIt = m_comparedCalls.find(expr.serial);
    // The call without actuals is in the prefix that the lowering makes for it
    if (expr.kind != Expr::PAREN && expr.role != Expr::ROLE_CALL_INDEX
        && expr.role != Expr::ROLE_CALL_SLICE) {
        compareCall(expr, calledIt == m_comparedCalls.end() ? nullptr : calledIt->second);
    }
    if (!expr.basep) return;
    const TypeDef& def = *expr.basep;
    if (isGenericType(&def)) {
        ++allp->compared["generic"];
        return;
    }
    const auto describe = [](const VType& type) {
        return std::string{kindName(type.kind)}
               + (type.typeName.empty() ? "" : " '" + type.typeName + "'");
    };
    VType type;
    if (actualType(expr, type) && !type.typeName.empty()) {
        ++allp->compared["type"];
        // A literal that the lowering leaves universal fits every type of its class
        const bool literal
            = type.universal && (type.kind == VType::REAL ? def.isReal() : def.isInteger());
        if ((plainTypeName(type.typeName) != plainTypeName(def.name) && !literal)
            || (type.kind == VType::ENUM && type.literals.size() != def.literals.size())
            || (type.kind == VType::RECORD && type.fields.size() != def.fields.size())) {
            allp->difference("type", expr.flp,
                             "'" + expr.text + "' (" + std::to_string(expr.kind) + "): lowering "
                                 + describe(type) + ", binder " + def.describe());
        }
    } else {
        ++allp->compared["untyped"];
    }
    const VType value = typeOfLowered(expr, resultp);
    ++allp->compared["value"];
    if (!sameCategory(value, def)) {
        allp->difference("value", expr.flp,
                         "'" + expr.text + "' (" + std::to_string(expr.kind) + "): lowering "
                             + describe(value) + ", binder " + def.describe());
    }
}

}  // namespace vhdlnative
