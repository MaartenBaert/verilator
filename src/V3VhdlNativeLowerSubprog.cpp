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
// Elaborates VHDL subprogram bodies and inlines their calls
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Error.h"
#include "V3FileLine.h"
#include "V3VhdlNativeLower.h"
#include "V3VhdlNativeLowerImpl.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vhdlnative {

//! Whether two declarations are one profile: a declaration of the same name and formal
//! types is a homograph of the other, whatever the names of its formals are
//! (IEEE 1076-2008 4.5.1, 12.3)
bool homograph(const SubprogramDecl& lhs, const SubprogramDecl& rhs) {
    if (lhs.kind != rhs.kind || lhs.returnType.mark != rhs.returnType.mark
        || lhs.returnType.objectName != rhs.returnType.objectName) {
        return false;
    }
    const auto formalTypes = [](const SubprogramDecl& sub) {
        std::vector<const TypeSpec*> types;
        for (const FormalDecl& formal : sub.formals) {
            types.insert(types.end(), formal.names.size(), &formal.type);
        }
        return types;
    };
    const std::vector<const TypeSpec*> lhsTypes = formalTypes(lhs);
    const std::vector<const TypeSpec*> rhsTypes = formalTypes(rhs);
    // The type mark decides, not the constraint written after it
    return lhsTypes.size() == rhsTypes.size()
           && std::equal(lhsTypes.begin(), lhsTypes.end(), rhsTypes.begin(),
                         [](const TypeSpec* const lp, const TypeSpec* const rp) {
                             return lp->mark == rp->mark && lp->objectName == rp->objectName
                                    && lp->elementMark == rp->elementMark
                                    && lp->constraintMark == rp->constraintMark;
                         });
}

void Lowering::registerComponents(const std::vector<ComponentDecl>& components) {
    for (const ComponentDecl& component : components) {
        declareName(component.name);
        m_components[component.name] = &component;
    }
}

void Lowering::registerSubprograms(const std::vector<SubprogramDecl>& decls, int frame, int part) {
    for (const SubprogramDecl& decl : decls) {
        // The signature's type marks are declared in the same declarative region, so a
        // standard package's type there needs this unit's use clause (IEEE 1076-2008 12.4)
        for (const FormalDecl& formal : decl.formals) checkStdTypeVisible(formal.type);
        if (decl.kind == SubprogramDecl::FUNCTION) checkStdTypeVisible(decl.returnType);
        declareName(decl.name, true);
        if (part >= 0 || frame >= 0) eraseObject(decl.name);
        std::vector<SubprogramRef>& refs = m_subprograms[decl.name];
        // A specification and its completing body are one subprogram; two of either in one
        // declarative region are not, while an inner region hides the outer one
        if (std::any_of(refs.begin(), refs.end(), [&](const SubprogramRef& ref) {
                return !ref.imported && ref.declp->hasBody == decl.hasBody && ref.part == part
                       && ref.frame == frame && homograph(*ref.declp, decl);
            })) {
            decl.flp->v3error(std::string{"VHDL: duplicate subprogram "}
                              + (decl.hasBody ? "body" : "declaration") + " for '" + decl.spelling
                              + "' (IEEE 1076-2008 12.3).");
            continue;
        }
        // A declaration of this unit hides an imported one of the same profile; the
        // declaration a package body completes is its own, not one it hides
        // (IEEE 1076-2008 12.4)
        refs.erase(std::remove_if(refs.begin(), refs.end(),
                                  [&](const SubprogramRef& ref) {
                                      return ref.imported && !ref.ownSpec
                                             && homograph(*ref.declp, decl);
                                  }),
                   refs.end());
        const ScopeSave* const scopep = frame >= 0  ? nullptr
                                        : part >= 0 ? &m_localParts[part]
                                                    : &m_moduleScope;
        refs.push_back(SubprogramRef{&decl, part, frame, false, false, "", scopep});
    }
}

std::vector<const Lowering::SubprogramRef*>
Lowering::visibleSubprograms(const std::string& name) const {
    std::vector<const SubprogramRef*> out;
    const auto it = m_subprograms.find(name);
    if (!it) return out;
    const std::vector<SubprogramRef>& refs = it->second;
    // A declaration of a nested inlining, or else of a nested part such as a process, hides
    // the homographs around it and overloads the rest (IEEE 1076-2008 12.3)
    const auto depth
        = [](const SubprogramRef& ref) { return std::make_pair(ref.frame, ref.part); };
    std::vector<const SubprogramRef*> nested;  // Only these can hide another declaration
    for (const SubprogramRef& ref : refs) {
        if (ref.frame >= 0 || ref.part >= 0) nested.push_back(&ref);
    }
    for (const SubprogramRef& ref : refs) {
        const bool hidden
            = std::any_of(nested.begin(), nested.end(), [&](const SubprogramRef* const otherp) {
                  return depth(*otherp) > depth(ref) && homograph(*otherp->declp, *ref.declp);
              });
        if (!hidden) out.push_back(&ref);
    }
    return out;
}

//! The subprograms that a name or an operator may denote here, in table order. That of a package,
//! `package.name` or `work.package.name`, denotes one that this package declares, and a predefined
//! operator by its expanded name none of the design. The operands of an operator choose, as for
//! the call itself, if one of them has a type.
std::vector<const Lowering::SubprogramRef*> Lowering::namedSubprograms(const Expr& name) const {
    if (name.predefined) return {};
    std::string packageName;
    if (name.kind != Expr::SELECTED || !name.a || !packageNameOf(*name.a, packageName)) {
        VType type;
        const bool typed = (name.kind == Expr::UNARY || name.kind == Expr::BINARY)
                           && !visibleSubprograms(name.text).empty()
                           && (actualType(*name.a, type) || (name.b && actualType(*name.b, type)));
        return typed ? userOperators(name, nullptr, true) : visibleSubprograms(name.text);
    }
    std::vector<const SubprogramRef*> out;
    const auto it = packageScope(packageName).subprograms.find(name.text);
    if (it && m_packagesp->packages.at(packageName).declared.count(name.text)) {
        for (const SubprogramRef& ref : it->second) out.push_back(&ref);
    }
    return out;
}

//! Whether an expression may call a function that does this or more, by its name or as an operator
bool Lowering::callsAny(const Expr& expr, SubprogramDecl::Behaviour least) const {
    if (expr.shared && m_shared.count(expr.source)) return false;  // They have run
    const TypeMemo memo{*this, expr};
    if (expr.kind == Expr::NAME || expr.kind == Expr::CALL || expr.kind == Expr::SELECTED
        || expr.kind == Expr::UNARY || expr.kind == Expr::BINARY) {
        const std::vector<const SubprogramRef*> refs = namedSubprograms(expr);
        if (refs.empty() && namesPackageFunction(expr)) return true;  // Nobody knows
        for (const SubprogramRef* const refp : refs) {
            if (behaviourOf(*refp) >= least) return true;
        }
    }
    const auto calls = [&](const ExprP& exprp) { return exprp && callsAny(*exprp, least); };
    return calls(expr.a) || calls(expr.b) || calls(expr.c)
           || std::any_of(expr.args.begin(), expr.args.end(), calls);
}

//! What a call does. A pure function only reads what changes in the default of a formal: its own,
//! or that of a function that it calls. An impure one may do so anywhere.
SubprogramDecl::Behaviour Lowering::behaviourOf(const SubprogramRef& ref) const {
    if (ref.declp->behaviour != SubprogramDecl::UNKNOWN) return ref.declp->behaviour;
    static const std::set<std::string> reporting{"report", "assert", "writeline",
                                                 "tee",    "finish", "stop"};
    bool reports = false;
    std::set<const SubprogramDecl*> seen;
    const std::function<bool(const SubprogramRef&)> reads = [&](const SubprogramRef& used) {
        const SubprogramDecl& subp = *used.declp;
        if (!seen.insert(&subp).second) return false;
        std::vector<const ScopeSave*> scopes{&declaredScope(used)};
        for (const std::string& name : subp.mentions) {  // `work.package.name`
            if (m_packagesp && m_packagesp->packages.count(name)) {
                scopes.push_back(&packageScope(name));
            }
        }
        const InlineEnv* const envp = used.frame >= 0 ? m_inlineFrames[used.frame].envp : nullptr;
        for (const std::string& name : subp.mentions) {
            const bool changing = subp.impure || subp.defaultMentions.count(name) != 0;
            reports = reports || reporting.count(name);
            if (changing
                && (name == "now" || name == "<<" || name == "input"
                    || (envp && envp->count(name)))) {
                return true;
            }
            for (const ScopeSave* const scopep : scopes) {
                if (changing && (scopep->scope.count(name) || scopep->aliases.count(name))) {
                    return true;
                }
                const auto it = scopep->subprograms.find(name);
                if (!it) continue;
                // The body cannot call an impure one, only name another of the same name
                for (const SubprogramRef& called : it->second) {
                    if ((changing || !called.declp->impure) && reads(called)) return true;
                }
            }
        }
        return false;
    };
    ref.declp->behaviour = reads(ref) ? SubprogramDecl::VARIES
                           : reports  ? SubprogramDecl::REPORTS
                                      : SubprogramDecl::SILENT;
    return ref.declp->behaviour;
}

//! Whether a subprogram opens a file to build its result while the design is elaborated
bool readsFile(const SubprogramDecl& subp) {
    return std::any_of(subp.decls.begin(), subp.decls.end(),
                       [](const Decl& decl) { return decl.kind == Decl::FILE && decl.init; });
}

bool Lowering::subprogramMatches(const Expr& call, const SubprogramDecl& sub,
                                 std::string& why) const {
    // A formal declaration can declare several names; positional actuals fill them in order
    const std::vector<std::pair<const FormalDecl*, std::string>> slots = formalSlots(sub);
    std::vector<bool> given(slots.size(), false);
    std::size_t positional = 0;
    for (std::size_t i = 0; i < call.actualCount(); ++i) {
        if (i >= call.formalNames.size() || call.formalNames[i].empty()) {
            ++positional;
            continue;
        }
        bool found = false;
        for (std::size_t s = 0; s < slots.size(); ++s) {
            if (slots[s].second != call.formalNames[i]) continue;
            if (given[s]) {
                why = "formal '" + call.formalNames[i] + "' is given twice";
                return false;
            }
            given[s] = true;
            found = true;
            break;
        }
        if (!found) {
            why = "no formal named '" + call.formalNames[i] + "'";
            return false;
        }
    }
    if (positional > slots.size()) {
        why = "more actuals than formals";
        return false;
    }
    for (std::size_t s = 0; s < slots.size(); ++s) {
        if (s < positional) {
            if (given[s]) {
                why = "formal '" + slots[s].second + "' is given twice";
                return false;
            }
            continue;
        }
        if (given[s]) continue;
        if (!slots[s].first->init) {
            why = "no actual for formal '" + slots[s].second + "'";
            return false;
        }
    }
    return true;
}

const SubprogramDecl* Lowering::resolveCall(const Expr& call, bool function,
                                            const SubprogramRef** foundpp, const VType* contextp) {
    const Expr& callee
        = call.a && (call.kind == Expr::INDEX || call.a->kind == Expr::SELECTED) ? *call.a : call;
    const std::string& name = callee.text;
    const std::vector<const SubprogramRef*> refs = namedSubprograms(callee);
    std::string firstWhy;
    bool withoutBody = false;
    bool sawOtherClass = false;
    std::vector<const SubprogramRef*> matching;
    for (const SubprogramRef* const refp : refs) {
        const SubprogramDecl& sub = *refp->declp;
        if ((sub.kind == SubprogramDecl::FUNCTION) != function) {
            sawOtherClass = true;
            continue;
        }
        if (!sub.hasBody) {
            withoutBody = true;
            continue;
        }
        std::string why;
        if (!subprogramMatches(call, sub, why)) {
            if (firstWhy.empty()) firstWhy = why;
            continue;
        }
        matching.push_back(refp);
    }
    if (matching.size() > 1) {
        // Several declarations take this many actuals, so the actuals' categories decide
        // which one is called (IEEE 1076-2008 12.5). A single declaration is not a
        // choice and keeps the acceptance `subprogramMatches` gave it.
        std::vector<const SubprogramRef*> fitting;
        for (const SubprogramRef* const refp : matching) {
            if (formalsAccept(call, *refp)) fitting.push_back(refp);
        }
        if (fitting.empty()) {
            unsupportedError(call.flp, "no declaration of '" + name + "' accepts the actuals");
            return nullptr;
        }
        if (fitting.size() > 1) {
            std::vector<const SubprogramRef*> exact;
            for (const SubprogramRef* const refp : fitting) {
                if (formalsExact(call, *refp)) exact.push_back(refp);
            }
            const bool ambiguous = exact.size() > 1;
            if (!exact.empty()) fitting = std::move(exact);
            if (fitting.size() > 1 && contextp) {
                // The result's context picks the declaration whose base type the enclosing
                // expression needs: an operand of a typed operator takes that one type
                // (IEEE 1076-2008 9.1), as does the actual of a typed formal
                std::vector<const SubprogramRef*> contextual;
                for (const SubprogramRef* const refp : fitting) {
                    VType retType;
                    if (!formalType(refp->declp->returnType, retType, &declaredScope(*refp))) {
                        continue;
                    }
                    if (sameBaseType(retType, *contextp)) contextual.push_back(refp);
                }
                if (!contextual.empty()) fitting = std::move(contextual);
            }
            if (ambiguous && fitting.size() > 1) {
                call.flp->v3error("VHDL: ambiguous call to '" + name + "'.");
                return nullptr;
            }
        }
        matching = std::move(fitting);
    } else if (matching.size() == 1 && !formalsAccept(call, *matching[0])) {
        // A single declaration is not a choice, but it still has to accept the actuals:
        // an actual of the wrong base type is a user error, not an overload ambiguity
        call.flp->v3error("VHDL: arguments to '" + name
                          + "' do not conform to its formal parameters.");
        return nullptr;
    }
    if (!matching.empty()) {
        if (foundpp) *foundpp = matching[0];
        return matching[0]->declp;
    }
    if (withoutBody) {
        unsupportedError(call.flp, "call to subprogram '" + name + "' whose body was not read");
    } else if (!refs.empty() && !firstWhy.empty()) {
        unsupportedError(call.flp,
                         "arguments to '" + name + "' match no declaration: " + firstWhy);
    } else if (!refs.empty() && sawOtherClass) {
        call.flp->v3error(
            "VHDL: '" + name + "' designates a "
            + (function ? "procedure, not a function." : "function, not a procedure."));
    }
    return nullptr;
}

//! A type mark that has no width until a constraint or context gives it one
bool isUnconstrainedMark(const std::string& mark) {
    return mark == "std_logic_vector" || mark == "std_ulogic_vector" || mark == "bit_vector"
           || mark == "unsigned" || mark == "signed" || mark == "string";
}

//! A vector or an array: one category for overload matching, as only the element type
//! separates them and that is not compared here
bool isVectorKind(const VType::Kind kind) { return kind == VType::VECTOR || kind == VType::ARRAY; }

//! The formal slots of a declaration, one per formal name, in the order positional actuals
//! fill them
std::vector<std::pair<const FormalDecl*, std::string>>
Lowering::formalSlots(const SubprogramDecl& sub) {
    std::vector<std::pair<const FormalDecl*, std::string>> slots;
    for (const FormalDecl& formal : sub.formals)
        for (const auto& name : formal.names) slots.emplace_back(&formal, name.first);
    return slots;
}

//! The category a type mark names, without resolving a constraint: an unconstrained formal
//! array has none to resolve to. False for a mark the frontend gives no category.
bool Lowering::markKind(const std::string& mark, VType::Kind& out) const {
    const auto declared = m_types.find(mark);
    if (declared != m_types.end()) {
        out = declared->second.kind;
        return true;
    }
    if (mark == "integer" || mark == "natural" || mark == "positive") {
        out = VType::INT;
        return true;
    }
    if (mark == "real") {
        out = VType::REAL;
        return true;
    }
    if (mark == "text" || mark == "line") {
        out = mark == "line" ? VType::LINE : VType::FILE;
        return true;
    }
    if (mark == "boolean" || mark == "std_logic" || mark == "std_ulogic") {
        out = VType::LOGIC;
        return true;
    }
    if (mark == "bit") {
        out = VType::BIT;
        return true;
    }
    if (isUnconstrainedMark(mark) || mark == "u_unsigned" || mark == "u_signed") {
        out = VType::VECTOR;
        return true;
    }
    return false;
}

//! The category an actual presents to a formal: what its literal, or what the static tables
//! know of the name. False when nothing is known, and an actual of unknown category fits any
//! declaration, as the choice only excludes what it can tell apart.
bool Lowering::actualKind(const Expr& expr, VType::Kind& out) const {
    switch (expr.kind) {
    case Expr::INT_LIT:
    case Expr::PHYS_LIT: out = VType::INT; return true;
    case Expr::REAL_LIT: out = VType::REAL; return true;
    case Expr::TRUE_LIT:
    case Expr::FALSE_LIT: out = VType::LOGIC; return true;
    case Expr::BITS_LIT: out = VType::VECTOR; return true;
    case Expr::STRING_LIT: out = VType::ARRAY; return true;
    case Expr::QUAL: return markKind(expr.text, out);
    case Expr::PAREN: return expr.a && actualKind(*expr.a, out);
    case Expr::UNARY: {
        if (!visibleSubprograms(expr.text).empty()) return false;
        if (expr.text == "??") {
            out = VType::LOGIC;
            return true;
        }
        if (expr.text == "and" || expr.text == "or" || expr.text == "xor" || expr.text == "nand"
            || expr.text == "nor" || expr.text == "xnor") {
            VType operand;
            if (!actualType(*expr.a, operand)) return false;
            out = operand.isVector()
                      ? (operand.kwd == VBasicDTypeKwd::BIT ? VType::BIT : VType::LOGIC)
                      : operand.kind;
            return true;
        }
        return expr.a && actualKind(*expr.a, out);
    }
    case Expr::NAME:
    case Expr::SELECTED:
    case Expr::INDEX:
    case Expr::SLICE: {
        if (expr.kind == Expr::INDEX && expr.a && expr.a->kind == Expr::NAME
            && (expr.a->text == "rising_edge" || expr.a->text == "falling_edge")) {
            out = VType::LOGIC;
            return true;
        }
        if (expr.kind == Expr::INDEX && expr.a && expr.a->kind == Expr::NAME
            && m_types.count(expr.a->text)) {
            return markKind(expr.a->text, out);  // A type conversion
        }
        VType type;
        if (typeOfDesignator(expr, type)) {
            out = type.kind;
            return true;
        }
        if (expr.kind != Expr::NAME) return false;
        // A constant the pre-scan folded has a value but no type entry of its own
        if (m_consts.count(expr.text) || m_preConsts.count(expr.text)) {
            out = VType::INT;
            return true;
        }
        if (isRealConst(expr.text)) {
            out = VType::REAL;
            return true;
        }
        if (m_enumConsts.count(expr.text)) {
            out = VType::ENUM;
            return true;
        }
        return false;
    }
    case Expr::ATTR: {
        if (expr.text == "length" || expr.text == "pos" || expr.text == "to_integer") {
            out = VType::INT;
            return true;
        }
        if (expr.text == "last_event" || expr.text == "last_active") {
            out = VType::INT;
            return true;
        }
        if (expr.text == "transaction") {
            out = VType::BIT;
            return true;
        }
        if (expr.text == "delayed" || expr.text == "last_value") {
            return expr.a && actualKind(*expr.a, out);
        }
        // Signal attributes that yield a boolean
        if (expr.text == "ascending" || expr.text == "event" || expr.text == "active"
            || expr.text == "quiet" || expr.text == "stable" || expr.text == "rising_edge"
            || expr.text == "falling_edge") {
            out = VType::LOGIC;
            return true;
        }
        if (expr.text == "high" || expr.text == "low" || expr.text == "left"
            || expr.text == "right") {
            VType prefix;
            bool known = false;
            if (expr.a && expr.a->kind == Expr::NAME) {
                TypeSpec spec;
                spec.flp = expr.flp;
                spec.mark = expr.a->text;
                known = formalType(spec, prefix);
            }
            if (!known && expr.a) known = typeOfDesignator(*expr.a, prefix);
            if (!known) return false;
            // An array attribute names the index type, which is a discrete scalar here
            out = prefix.isVector() ? VType::INT : prefix.kind;
            return true;
        }
        return false;
    }
    case Expr::BINARY:
        if (!userOperators(expr, nullptr).empty()) return false;
        if (expr.text == "=" || expr.text == "/=" || expr.text == "<" || expr.text == ">"
            || expr.text == "<=" || expr.text == ">=" || expr.text == "?=" || expr.text == "?/="
            || expr.text == "?<" || expr.text == "?>" || expr.text == "?<="
            || expr.text == "?>=") {
            out = VType::LOGIC;  // The frontend models BOOLEAN as one logic bit
            return true;
        }
        if (!expr.a || !expr.b) return false;
        VType::Kind aKind;
        VType::Kind bKind;
        if (!actualKind(*expr.a, aKind) || !actualKind(*expr.b, bKind)) return false;
        if (aKind == bKind) {
            out = aKind;
            return true;
        }
        if (isVectorKind(aKind) && bKind == VType::INT) {
            out = aKind;  // A shift keeps its vector
            return true;
        }
        if (aKind == VType::INT && isVectorKind(bKind)) {
            out = bKind;
            return true;
        }
        if ((aKind == VType::INT || aKind == VType::REAL)
            && (bKind == VType::INT || bKind == VType::REAL)) {
            out = VType::REAL;  // Mixed-mode numeric arithmetic yields REAL
            return true;
        }
        return false;
    default: return false;
    }
}

//! Whether an actual of `actual` category may be associated with a formal of `formal`
//! category (IEEE 1076-2008 12.5). The frontend models no conversion except the numeric
//! literals' universal type, so the categories have to agree.
bool Lowering::kindAccepts(VType::Kind formal, VType::Kind actual) {
    if (formal == actual) return true;
    if (isVectorKind(formal) && isVectorKind(actual)) return true;
    if ((formal == VType::INT || formal == VType::REAL)
        && (actual == VType::INT || actual == VType::REAL)) {
        return true;
    }
    return false;
}

void Lowering::collectExprNodes(const Expr& expr, std::set<uint64_t>& nodes) {
    nodes.insert(expr.serial);
    if (expr.a) collectExprNodes(*expr.a, nodes);
    if (expr.b) collectExprNodes(*expr.b, nodes);
    if (expr.c) collectExprNodes(*expr.c, nodes);
    for (const ExprP& argp : expr.args) {
        if (argp) collectExprNodes(*argp, nodes);
    }
    for (const std::vector<ExprP>& choices : expr.choices) {
        for (const ExprP& choicep : choices) {
            if (choicep) collectExprNodes(*choicep, nodes);
        }
    }
}

//! Types a declaration and a value present to overload resolution
bool Lowering::actualType(const Expr& expr, VType& out) const {
    // The outermost inference owns the results for its whole expression, so a chain or a
    // nest of calls types each node once rather than once per node above it
    const TypeMemo memo{*this, expr};
    if (m_loweredNodes.count(expr.serial)) {
        const auto cached = m_actualTypes.find(expr.serial);
        if (cached != m_actualTypes.end()) {
            if (!cached->second.known) return false;
            out = cached->second.type;
            return true;
        }
        ActualType entry;
        entry.known = actualTypeUncached(expr, entry.type);
        m_actualTypes.emplace(expr.serial, entry);
        if (!entry.known) return false;
        out = entry.type;
        return true;
    }
    return actualTypeUncached(expr, out);
}

bool Lowering::actualTypeUncached(const Expr& expr, VType& out) const {
    switch (expr.kind) {
    case Expr::INT_LIT:
        out = VType{};
        out.kind = VType::INT;
        out.typeName = "integer";
        out.universal = true;
        return true;
    case Expr::REAL_LIT:
        out = VType{};
        out.kind = VType::REAL;
        out.typeName = "real";
        out.universal = true;
        return true;
    case Expr::PHYS_LIT: {
        // A unit that a type of the design declares does not tell which type it is
        int64_t factor = 0;
        if (!predefinedUnit(expr.text, factor) || m_designp->unitFactors.count(expr.text)) {
            return false;
        }
        out = timeType(expr.flp);
        return true;
    }
    case Expr::TRUE_LIT:
    case Expr::FALSE_LIT:
        out = VType{};
        out.kind = VType::LOGIC;
        out.typeName = "boolean";
        return true;
    case Expr::PAREN: return expr.a && actualType(*expr.a, out);
    case Expr::UNARY: return actualTypeUnary(expr, out);
    case Expr::BINARY: return actualTypeBinary(expr, out);
    case Expr::QUAL: {
        TypeSpec spec;
        spec.flp = expr.flp;
        spec.mark = expr.text;
        return formalType(spec, out);
    }
    case Expr::NAME:
    case Expr::SELECTED:
    case Expr::SLICE: return actualTypeName(expr, out);
    case Expr::INDEX: return actualTypeIndex(expr, out);
    case Expr::ATTR: return actualTypeAttr(expr, out);
    case Expr::CALL: return actualTypeCall(expr, out);
    default: return false;
    }
}

//! Type a unary expression, or the element type a logical reduction yields
bool Lowering::actualTypeUnary(const Expr& expr, VType& out) const {
    bool decided = false;
    if (userOperatorType(expr, out, decided)) return true;
    if (decided) return false;
    // The explicit condition operator yields boolean (IEEE 1076-2008 9.2.9)
    if (expr.text == "??") {
        out = VType{};
        out.kind = VType::LOGIC;
        out.typeName = "boolean";
        return true;
    }
    if (expr.text == "and" || expr.text == "or" || expr.text == "xor" || expr.text == "nand"
        || expr.text == "nor" || expr.text == "xnor") {
        VType operand;
        if (!expr.a || !actualType(*expr.a, operand)) return false;
        if (operand.isVector()) {
            out = elementType(operand, expr.flp);
            out.typeName = operand.kwd == VBasicDTypeKwd::BIT ? "bit" : "std_ulogic";
        } else {
            out = operand;
        }
        return true;
    }
    return expr.a && actualType(*expr.a, out);
}

static bool isLogicalOperator(const std::string& op) {
    return op == "and" || op == "or" || op == "xor" || op == "nand" || op == "nor" || op == "xnor";
}

static bool isMatchingOperator(const std::string& op) {
    return op == "?=" || op == "?/=" || op == "?<" || op == "?<=" || op == "?>" || op == "?>=";
}

//! Whether an expression consists of character literals, so that only its context has its type
bool isLogicLiteral(const Expr& expr) {
    switch (expr.kind) {
    case Expr::CHAR_LIT: return true;
    case Expr::PAREN: return expr.a && isLogicLiteral(*expr.a);
    case Expr::UNARY: return expr.text == "not" && isLogicLiteral(*expr.a);
    case Expr::BINARY:
        return isLogicalOperator(expr.text) && isLogicLiteral(*expr.a) && isLogicLiteral(*expr.b);
    default: return false;
    }
}

//! Result type of a binary operator over its operands' types
bool Lowering::actualTypeBinary(const Expr& expr, VType& out) const {
    bool decided = false;
    if (!isMatchingOperator(expr.text)) {
        if (userOperatorType(expr, out, decided)) return true;
        if (decided) return false;
    }
    return predefinedBinaryType(expr, out);
}

//! The same if it is no operator of the design
bool Lowering::predefinedBinaryType(const Expr& expr, VType& out) const {
    const std::string& op = expr.text;
    if (isMatchingOperator(op)) {
        // A matching operator returns the operand's element type, bit or std_ulogic, not
        // boolean (IEEE 1076-2008 9.2.3)
        VType operand;
        const bool bits = (actualType(*expr.a, operand) || actualType(*expr.b, operand))
                          && (operand.kind == VType::BIT || operand.kwd == VBasicDTypeKwd::BIT);
        out = VType{};
        out.kind = bits ? VType::BIT : VType::LOGIC;
        out.typeName = bits ? "bit" : "std_ulogic";
        return true;
    }
    if (op == "=" || op == "/=" || op == "<" || op == "<=" || op == ">" || op == ">=") {
        out = VType{};
        out.kind = VType::LOGIC;
        out.typeName = "boolean";
        return true;
    }
    VType aType;
    VType bType;
    const bool knownA = actualType(*expr.a, aType);
    const bool knownB = actualType(*expr.b, bType);
    // Two characters join to a string, not to a wider character
    const auto isCharacter = [](const Expr& operand, bool known, const VType& type) {
        return known ? type.typeName == "character" : operand.kind == Expr::CHAR_LIT;
    };
    if (op == "&" && (knownA || knownB) && isCharacter(*expr.a, knownA, aType)
        && isCharacter(*expr.b, knownB, bType)) {
        out = stringType(expr.flp, 2);
        return true;
    }
    if (op == "&" && knownA != knownB) {
        // A literal beside an array is of that array's type
        const Expr& other = knownA ? *expr.b : *expr.a;
        const VType& array = knownA ? aType : bType;
        if (array.kind != VType::ARRAY
            || (other.kind != Expr::STRING_LIT && other.kind != Expr::BITS_LIT
                && other.kind != Expr::CHAR_LIT)) {
            return false;
        }
        out = array;
        return true;
    }
    if (knownA != knownB && isLogicalOperator(op)) {
        // So is one beside a scalar, and one beside an array is of the type of its elements
        const VType& type = knownA ? aType : bType;
        const bool logic = type.isVector() || type.kind == VType::LOGIC || type.kind == VType::BIT;
        if (!logic || !isLogicLiteral(knownA ? *expr.b : *expr.a)) return false;
        out = type;
        return true;
    }
    return knownA && knownB && binaryResultType(expr.flp, op, aType, bType, out);
}

//! Whether an operator of the design may take the operands of `expr`, which are overloaded or of
//! the type `type`, and give the type of the context
bool Lowering::mayBeUserOperator(const Expr& expr, const VType* contextp,
                                 const VType& type) const {
    std::array<std::vector<VType>, 2> possible{overloadedTypes(*expr.a), overloadedTypes(*expr.b)};
    for (std::vector<VType>& types : possible) {
        if (types.empty()) types.push_back(type);
    }
    const std::vector<const SubprogramRef*> visible = visibleSubprograms(expr.text);
    return std::any_of(visible.begin(), visible.end(), [&](const SubprogramRef* const refp) {
        const auto slots = formalSlots(*refp->declp);
        const ScopeSave& scope = declaredScope(*refp);
        VType given;
        if (slots.size() != 2
            || (contextp && formalType(refp->declp->returnType, given, &scope)
                && !sameBaseType(given, *contextp))) {
            return false;
        }
        for (std::size_t i = 0; i < 2; ++i) {
            VType formal;
            if (!formalType(slots[i].first->type, formal, &scope)) continue;
            if (std::none_of(possible[i].begin(), possible[i].end(), [&](const VType& operand) {
                    return sameBaseType(formal, operand);
                })) {
                return false;
            }
        }
        return true;
    });
}

//! Whether a logical operator only evaluates its right operand if the left one does not give the
//! result: the predefined one for bit and boolean does (IEEE 1076-2008 9.2.2). `type` is that of
//! the operands. No operator of the design takes them and gives the type of the context, as far as
//! their types are known.
Lowering::Skips Lowering::skipsOperand(const Expr& expr, const VType* contextp,
                                       VType& type) const {
    if (expr.text == "xor" || expr.text == "xnor") return Skips::NEVER;
    std::array<VType, 2> types;
    std::array<bool, 2> overloaded{};
    if (!predefinedBinaryType(expr, type)) {
        if (pickOperandTypes(expr, contextp, types, overloaded)
            && (overloaded[0] || overloaded[1])) {
            type = types[0].isVector() ? types[0] : types[1];
        } else {
            for (const Expr* const operandp : {expr.a.get(), expr.b.get()}) {
                const Expr* exprp = operandp;
                while (exprp->kind == Expr::PAREN && exprp->a) exprp = exprp->a.get();
                const bool array
                    = exprp->kind == Expr::AGG_POSITIONAL || exprp->kind == Expr::AGG_NAMED
                      || exprp->kind == Expr::AGG_OTHERS || exprp->kind == Expr::BITS_LIT
                      || exprp->kind == Expr::STRING_LIT;
                // No operator for std_ulogic or an array does
                if (array
                    || (actualType(*exprp, type) && type.kind != VType::BIT
                        && type.typeName != "boolean")) {
                    return Skips::NEVER;
                }
            }
            if (!contextp) return Skips::UNKNOWN;
            type = *contextp;
        }
        // An operator of the design may take them instead, which evaluates both
        if (!expr.predefined && mayBeUserOperator(expr, contextp, type)) return Skips::UNKNOWN;
    }
    return type.typeName == "boolean" || type.kind == VType::BIT ? Skips::DECIDED : Skips::NEVER;
}

//! Result type of a predefined or package operator that is neither relational nor matching
bool Lowering::binaryResultType(FileLine* flp, const std::string& op, const VType& aType,
                                const VType& bType, VType& out) const {
    if (isLogicalOperator(op)) {
        if (aType.isVector() || bType.isVector()) {
            out = aType.isVector() ? aType : bType;
            out.width = std::max(aType.width, bType.width);
            if (aType.typeName != bType.typeName) out.typeName.clear();
        } else {
            out = aType;
            if (aType.typeName != bType.typeName) out.typeName.clear();
        }
        return true;
    }
    if (op == "&") {
        if (!aType.isVector() && !bType.isVector()) return false;
        // A character is a vector of bits here, but an element of the string beside it
        const bool rightArray
            = !aType.isVector() || (aType.kind != VType::ARRAY && bType.kind == VType::ARRAY);
        out = rightArray ? bType : aType;
        out.width = aType.width + bType.width;
        out.dtp = nullptr;
        if (aType.typeName != bType.typeName) out.typeName.clear();
        return true;
    }
    if (op == "sll" || op == "srl" || op == "sla" || op == "sra" || op == "rol" || op == "ror") {
        if (!aType.isVector() && !bType.isVector()) return false;
        out = aType.isVector() ? aType : bType;
        return true;
    }
    // A fixed-point value with an integer or a real is a fixed-point value
    // (ieee.fixed_pkg); the bounds follow the operator and are fixed at lowering
    if (isFixedType(aType) && (bType.kind == VType::REAL || bType.isInt())) {
        out = aType;
        return true;
    }
    if (isFixedType(bType) && (aType.kind == VType::REAL || aType.isInt())) {
        out = bType;
        return true;
    }
    if (aType.kind == VType::INT && bType.kind == VType::INT) {
        // An operator keeps a physical type, also with an integer as the other operand of a
        // multiplication or division, while physical/physical is an integer (IEEE 1076-2008
        // 9.2.7). Otherwise a universal operand takes the type of the other one.
        const bool scaled = op == "*" || op == "/";
        if (aType.isPhysical() && (!scaled || !bType.isPhysical())) {
            out = aType;
        } else if (bType.isPhysical() && !aType.isPhysical()) {
            out = bType;
        } else {
            out = intType(flp);
            out.typeName = (aType.universal ? bType : aType).typeName;
            out.universal = aType.universal && bType.universal;
            if (aType.isPhysical()) {  // The ratio of two values
                out.typeName = "integer";
                out.universal = true;
            }
        }
        return true;
    }
    if (aType.kind == VType::REAL || bType.kind == VType::REAL) {
        // A physical value multiplied or divided by a real keeps its type
        if ((op == "*" || op == "/") && aType.isPhysical() && bType.kind == VType::REAL) {
            out = aType;
            return true;
        }
        if ((op == "*" || op == "/") && bType.isPhysical() && aType.kind == VType::REAL) {
            out = bType;
            return true;
        }
        out = VType{};
        out.kind = VType::REAL;
        out.typeName = aType.kind == VType::REAL && !aType.universal ? aType.typeName
                       : bType.kind == VType::REAL                   ? bType.typeName
                                                                     : aType.typeName;
        out.universal = aType.universal && bType.universal;
        return true;
    }
    if (aType.isVector() && bType.isVector()) {
        out = aType;
        if (op == "*") {
            out.width = aType.width + bType.width;
        } else if (op == "mod" || op == "rem") {
            out.width = bType.width;
        } else if (op != "/") {
            out.width = std::max(aType.width, bType.width);
        }
        out.dtp = nullptr;
        if (aType.typeName != bType.typeName) out.typeName.clear();
        return true;
    }
    if ((aType.isVector() && bType.isInt()) || (aType.isInt() && bType.isVector())) {
        // The numeric packages give a vector and an integer the vector's type
        out = aType.isVector() ? aType : bType;
        if (op == "*") out.width *= 2;
        out.dtp = nullptr;
        return true;
    }
    return false;
}

//! The result type of the user-defined operator an expression calls; false with `decided`
//! set when one may be called but the context has to say which
bool Lowering::userOperatorType(const Expr& expr, VType& out, bool& decided) const {
    decided = false;
    const std::vector<const SubprogramRef*> matches = userOperators(expr, nullptr);
    if (matches.empty()) return false;
    decided = true;
    if (matches.size() > 1
        || !formalType(matches[0]->declp->returnType, out, &declaredScope(*matches[0]))) {
        return false;
    }
    // A relational operator with another result does not hide the predefined one
    const std::string& op = expr.text;
    const bool relational
        = op == "=" || op == "/=" || op == "<" || op == "<=" || op == ">" || op == ">=";
    return !relational || out.typeName == "boolean";
}

//! Type a name designator, including a bare call or a previously lowered constant
bool Lowering::actualTypeName(const Expr& expr, VType& out) const {
    if (typeOfDesignator(expr, out)) return true;
    if (expr.kind == Expr::SLICE) {
        VType base;
        if (!actualType(*expr.a, base)) return false;
        if (dynamicSliceType(expr, base, out)) return true;
        // A slice of a string is one whatever its length
        out = base;
        return isCharacterArray(out);
    }
    if (expr.kind == Expr::SELECTED) return packageCallType(expr, out);
    if (expr.kind != Expr::NAME) return false;
    if (m_subprograms.count(expr.text)) {
        Expr call{Expr::CALL};
        call.flp = expr.flp;
        call.text = expr.text;
        call.spelling = expr.spelling;
        return actualType(call, out);
    }
    if (m_consts.count(expr.text) || m_preConsts.count(expr.text)) {
        out = VType{};
        out.kind = VType::INT;
        out.typeName = "integer";
        out.universal = true;
        return true;
    }
    // A constant whose value was lowered before its type folded keeps its VHDL type
    // here, which is what an operator overload sees when it reads an operand
    const auto constTypeIt = m_constTypes.find(expr.text);
    if (constTypeIt != m_constTypes.end()) {
        out = constTypeIt->second;
        return true;
    }
    if (isRealConst(expr.text)) {
        out = VType{};
        out.kind = VType::REAL;
        out.typeName = "real";
        return true;
    }
    if (expr.text == "now" && !activeEnv().count(expr.text) && !m_scope.count(expr.text)
        && !m_aliases.count(expr.text) && !m_enumConsts.count(expr.text)) {
        out = timeType(expr.flp);
        return true;
    }
    // A unit without its number, `n * ns`; one of the design does not tell its type here either
    int64_t unit = 0;
    if (unitValue(expr, unit) && !m_designp->unitFactors.count(expr.text)) {
        out = timeType(expr.flp);
        return true;
    }
    return false;
}

//! Type an indexed expression, which may be an array index, a call or a conversion
bool Lowering::actualTypeIndex(const Expr& expr, VType& out) const {
    if (expr.a && expr.a->kind == Expr::NAME
        && (expr.a->text == "rising_edge" || expr.a->text == "falling_edge"
            || expr.a->text == "is_x" || expr.a->text == "is_x01" || expr.a->text == "is_x01z"
            || expr.a->text == "is_ux01")) {
        out = VType{};
        out.kind = VType::LOGIC;
        out.typeName = "boolean";
        return true;
    }
    // A prefix that names a type mark is a conversion, not an index of a type object
    const bool typeMark = expr.a && expr.a->kind == Expr::NAME && m_types.count(expr.a->text) != 0;
    if (!typeMark && typeOfDesignator(expr, out)) return true;
    // The parser writes an array index, a function call, and a type conversion all as
    // INDEX; the prefix says which.
    if (expr.a && expr.a->kind == Expr::SELECTED) return packageCallType(*expr.a, out);
    if (!expr.a || expr.a->kind != Expr::NAME) return false;
    if (isToStringFunction(expr.a->text) && !m_subprograms.count(expr.a->text)) {
        out = stringType(expr.flp, 1);  // Its length is the lowered value's
        return true;
    }
    if (m_subprograms.count(expr.a->text)) {
        // The call borrows these actuals, so their inferred types are the ones the INDEX
        // node's own resolution keeps
        Expr call{Expr::CALL};
        call.flp = expr.flp;
        call.text = expr.a->text;
        call.spelling = expr.a->spelling;
        call.formalNames = expr.formalNames;
        for (const ExprP& argp : expr.args) call.borrowedArgs.push_back(argp.get());
        return actualType(call, out);
    }
    // A type conversion carries its mark, and an unconstrained array mark takes the
    // operand's bounds (IEEE 1076-2008 9.3.6). Overload resolution needs this: without
    // it a user-defined operator over an unrelated type is selected for the built-in
    // operator, as poc's `"xor"(T_POLARITY, std_logic_vector)` was for
    // `std_logic_vector(z(...)) xor p`.
    if (expr.args.size() != 1 || !expr.args[0]) return false;
    VType operandType;
    if (!actualType(*expr.args[0], operandType)) return false;
    const auto declared = m_types.find(expr.a->text);
    if (declared != m_types.end()) {
        out = declared->second;
        if (!out.dtp) {
            out.width = operandType.width;
            out.takeBounds(operandType);
        }
        return true;
    }
    if (expr.a->text == "integer" || expr.a->text == "natural" || expr.a->text == "positive"
        || expr.a->text == "to_integer") {
        out = intType(expr.flp);
        return true;
    }
    // A conversion to a predefined scalar such as boolean has that type, not the operand's
    TypeSpec scalarMark;
    scalarMark.flp = expr.flp;
    scalarMark.mark = expr.a->text;
    if (formalType(scalarMark, out) && !out.isVector()) return true;
    if (!isConversion(expr.a->text) || !operandType.isVector()) return false;
    out = literalVectorType(expr.flp, expr.a->text, operandType.width);
    out.takeBounds(operandType);
    return true;
}

//! Type an attribute, from the attribute's own result or from its prefix type
bool Lowering::actualTypeAttr(const Expr& expr, VType& out) const {
    if (expr.text == "length" || expr.text == "pos" || expr.text == "to_integer") {
        out = intType(expr.flp);
        out.universal = true;
        return true;
    }
    if (expr.text == "image" || expr.text == "instance_name" || expr.text == "path_name") {
        out = stringType(expr.flp, 1);  // Its length is the lowered value's
        return true;
    }
    if (expr.text == "driving_value") return typeOfDesignator(*expr.a, out);
    if (expr.text == "last_event" || expr.text == "last_active") {
        out = timeType(expr.flp);
        return true;
    }
    if (expr.text == "transaction") {
        out = VType{};
        out.kind = VType::BIT;
        out.typeName = "bit";
        return true;
    }
    if (expr.text == "delayed" || expr.text == "last_value") {
        return expr.a && actualType(*expr.a, out);
    }
    // Signal attributes that yield a boolean
    if (expr.text == "ascending" || expr.text == "event" || expr.text == "active"
        || expr.text == "quiet" || expr.text == "stable" || expr.text == "rising_edge"
        || expr.text == "falling_edge") {
        out = VType{};
        out.kind = VType::LOGIC;
        out.typeName = "boolean";
        return true;
    }
    if (expr.text == "val" || expr.text == "value" || expr.text == "succ" || expr.text == "pred"
        || expr.text == "leftof" || expr.text == "rightof") {
        TypeSpec spec;
        spec.flp = expr.flp;
        if (!expr.a || expr.a->kind != Expr::NAME) return false;
        spec.mark = expr.a->text;
        return formalType(spec, out);
    }
    if (expr.text == "high" || expr.text == "low" || expr.text == "left" || expr.text == "right") {
        VType prefix;
        bool known = false;
        if (expr.a && expr.a->kind == Expr::NAME) {
            TypeSpec spec;
            spec.flp = expr.flp;
            spec.mark = expr.a->text;
            known = formalType(spec, prefix);
        }
        if (!known && expr.a) known = typeOfDesignator(*expr.a, prefix);
        if (!known) return false;
        const VType* const levelp = indexRangeLevel(expr, prefix);
        if (!levelp) return false;
        out = *levelp;
        if (levelp->indexp) {
            out = *levelp->indexp;
        } else if (prefix.isVector() && prefix.typeName != "character") {
            out = intType(expr.flp);
            out.universal = true;  // An integer index type is not recorded
        }
        return true;
    }
    return false;
}

//! Type a call of a package's function by its expanded name, when all of that name agree
bool Lowering::packageCallType(const Expr& name, VType& out) const {
    std::string pkgName;
    if (!name.a || !packageNameOf(*name.a, pkgName)) return false;
    const TypeSpec* returnp = nullptr;
    for (const SubprogramDecl* const subp : m_packagesp->packages.at(pkgName).subprograms) {
        if (subp->name != name.text || subp->kind != SubprogramDecl::FUNCTION) continue;
        if (returnp && returnp->mark != subp->returnType.mark) return false;
        returnp = &subp->returnType;
    }
    return returnp && formalType(*returnp, out, &packageScope(pkgName));
}

//! Type a call by its conversion mark or by its single matching subprogram
bool Lowering::actualTypeCall(const Expr& expr, VType& out) const {
    TypeSpec spec;
    spec.flp = expr.flp;
    spec.mark = expr.text;
    if (formalType(spec, out)) return true;  // A type conversion carries its mark
    // Each actual of this call is typed once for all its candidates; without the memo a
    // call at one level is inferred again for every candidate of every level above it
    const TypeMemo memo{*this, expr};
    std::vector<const SubprogramRef*> candidates;
    for (const SubprogramRef* const refp : visibleSubprograms(expr.text)) {
        const SubprogramDecl* const subp = refp->declp;
        if (subp->kind != SubprogramDecl::FUNCTION || !subp->hasBody) continue;
        std::string why;
        if (!subprogramMatches(expr, *subp, why)) continue;
        if (!formalsAccept(expr, *refp)) continue;
        candidates.push_back(refp);
    }
    if (candidates.size() != 1) return false;
    const SubprogramRef& ref = *candidates.front();
    return formalType(ref.declp->returnType, out, &declaredScope(ref));
}

//! The types a call or user-defined operator may have when its actuals fit several
//! declarations exactly, so that only the result type tells them apart; else empty
std::vector<VType> Lowering::overloadedTypes(const Expr& expr) const {
    const Expr* exprp = &expr;
    while (exprp->kind == Expr::PAREN && exprp->a) exprp = exprp->a.get();
    std::vector<const SubprogramRef*> candidates;
    if (exprp->kind == Expr::BINARY || exprp->kind == Expr::UNARY) {
        candidates = userOperators(*exprp, nullptr);
    } else {
        const Expr* const namep = exprp->kind == Expr::INDEX ? exprp->a.get() : exprp;
        if (!namep || (namep->kind != Expr::NAME && namep->kind != Expr::CALL)) return {};
        const std::vector<const SubprogramRef*> visible = visibleSubprograms(namep->text);
        if (visible.size() < 2) return {};
        for (const SubprogramRef* const refp : visible) {
            const SubprogramDecl& sub = *refp->declp;
            std::string why;
            if (sub.kind == SubprogramDecl::FUNCTION && sub.hasBody
                && subprogramMatches(*exprp, sub, why) && formalsExact(*exprp, *refp)) {
                candidates.push_back(refp);
            }
        }
    }
    std::vector<VType> types;
    if (candidates.size() < 2) return types;
    for (const SubprogramRef* const refp : candidates) {
        VType type;
        if (formalType(refp->declp->returnType, type, &declaredScope(*refp))) {
            types.push_back(type);
        }
    }
    return types;
}

//! Whether the predefined and package operators take operands of these types, with a result
//! the context takes
bool Lowering::operatorTakes(FileLine* flp, const std::string& op, const VType& lhs,
                             const VType& rhs, const VType* contextp) const {
    const auto numericVector = [this](const VType& type) {
        return type.typeName == "unsigned" || type.typeName == "signed"
               || (type.isPredefinedVector() && type.kwd == VBasicDTypeKwd::LOGIC
                   && (usesStd("std_logic_arith") || usesStd("std_logic_unsigned")
                       || usesStd("std_logic_signed") || usesStd("numeric_std_unsigned")
                       || usesStd("numeric_std_signed")));
    };
    const auto numeric = [&](const VType& type) {
        return type.kind == VType::INT || type.kind == VType::REAL || numericVector(type);
    };
    const bool same = sameBaseType(lhs, rhs);
    const bool mixed = (lhs.isInt() && numericVector(rhs)) || (rhs.isInt() && numericVector(lhs));
    VType result;
    if (op == "=" || op == "/=" || op == "<" || op == "<=" || op == ">" || op == ">=") {
        result.typeName = "boolean";
        if (!same && !mixed) return false;
    } else if (op == "+" || op == "-" || op == "*" || op == "/" || op == "mod" || op == "rem") {
        const bool scaled = (op == "*" || op == "/") && lhs.isInt() && rhs.isInt();
        if (!numeric(lhs) || !numeric(rhs) || !(same || mixed || scaled)) return false;
        if (!binaryResultType(flp, op, lhs, rhs, result)) return false;
    } else {
        const bool logical = lhs.kind == VType::LOGIC || lhs.kind == VType::BIT || lhs.isVector();
        if (!logical || !same) return false;
        result = lhs;
    }
    return !contextp || sameBaseType(result, *contextp);
}

//! Pick the types of overloaded operands that the operator, the other operand and the
//! context leave possible (IEEE 1076-2008 12.5). `overloaded` says which operands are; false
//! when their types stay ambiguous.
bool Lowering::pickOperandTypes(const Expr& expr, const VType* contextp,
                                std::array<VType, 2>& types,
                                std::array<bool, 2>& overloaded) const {
    const std::array<const Expr*, 2> operands{expr.a.get(), expr.b.get()};
    std::array<std::vector<VType>, 2> possible{overloadedTypes(*expr.a), overloadedTypes(*expr.b)};
    overloaded = {!possible[0].empty(), !possible[1].empty()};
    if (!overloaded[0] && !overloaded[1]) return true;
    std::array<bool, 2> open{};  // The operand takes its type from the other one
    for (std::size_t i = 0; i < 2; ++i) {
        if (overloaded[i]) continue;
        VType type;
        open[i] = !actualType(*operands[i], type);
        possible[i].push_back(type);
    }
    const auto literalFits = [](const Expr& literal, const VType& type) {
        if (literal.kind == Expr::CHAR_LIT) return charLiteralFits(type, literal.charValue);
        if (literal.kind == Expr::NAME) return type.declares(literal.text);
        return type.isVector() || type.kind == VType::RECORD;
    };
    int count = 0;
    for (const VType& lhs : possible[0]) {
        for (const VType& rhs : possible[1]) {
            if (open[0] && !literalFits(*operands[0], rhs)) continue;
            if (open[1] && !literalFits(*operands[1], lhs)) continue;
            const VType& lhsType = open[0] ? rhs : lhs;
            const VType& rhsType = open[1] ? lhs : rhs;
            if (!operatorTakes(expr.flp, expr.text, lhsType, rhsType, contextp)) continue;
            types = {lhsType, rhsType};
            ++count;
        }
    }
    return count == 1;
}

//! The base type of a formal, without needing a constraint. Constraints do not distinguish
//! overloads; the base element type and signing do.
//! `scopep` is the scope that declares the formal, where it is not the current one.
bool Lowering::formalType(const TypeSpec& spec, VType& out, const ScopeSave* scopep) const {
    const std::string& mark = spec.mark;
    if (!spec.pkg.empty() && m_packagesp) {
        const auto pkgIt = m_packagesp->packages.find(spec.pkg);
        if (pkgIt != m_packagesp->packages.end()) {
            const auto typeIt = pkgIt->second.types.find(mark);
            if (typeIt != pkgIt->second.types.end()) {
                out = typeIt->second;
                return true;
            }
        }
    }
    if ((scopep ? scopep->ambiguousTypes : m_ambiguousTypes).count(mark)) return false;
    const auto declared = (scopep ? scopep->types : m_types).find(mark);
    if (declared) {
        out = declared->second;
        return true;
    }
    if (!spec.flp) return false;
    if (mark == "integer" || mark == "natural" || mark == "positive") {
        out = intType(spec.flp);
        return true;
    }
    if (mark == "real") {
        out = VType{};
        out.kind = VType::REAL;
        out.typeName = "real";
        return true;
    }
    if (mark == "boolean" || mark == "std_logic" || mark == "std_ulogic" || mark == "bit") {
        out = VType{};
        out.kind = mark == "bit" ? VType::BIT : VType::LOGIC;
        out.dtp = findBasic(spec.flp, mark == "bit" ? VBasicDTypeKwd::BIT : VBasicDTypeKwd::LOGIC);
        out.typeName = mark == "bit" ? "bit" : (mark == "boolean" ? "boolean" : mark);
        return true;
    }
    // A character is a VHDL array element, not a numeric_std vector, so it signs like
    // `stringType` builds one; mismatched signing would make every string actual fail to
    // match a `string` formal
    if (mark == "character") {
        out = vectorType(spec.flp, VBasicDTypeKwd::LOGIC, VSigning::NOSIGN, 8);
        out.typeName = "character";
        return true;
    }
    if (mark == "string") {
        out = openStringType(spec.flp);
        return true;
    }
    if (mark == "severity_level") {
        out = severityType(spec.flp);
        return true;
    }
    if (isTimeMark(mark)) {
        out = timeType(spec.flp, mark);
        return true;
    }
    if (mark == "text" || mark == "line") {
        out = VType{};
        out.kind = mark == "line" ? VType::LINE : VType::FILE;
        out.typeName = mark;
        return true;
    }
    if (isUnconstrainedMark(mark) || mark == "u_unsigned" || mark == "u_signed") {
        out = unconstrainedVectorType(mark);
        return true;
    }
    return predefinedArrayType(spec.flp, mark, out);
}

//! Whether an actual may be associated with a formal of the given base type
bool Lowering::typesMatch(const VType& formal, const VType& actual) {
    if (formal.kind == actual.kind && formal.isPhysical() == actual.isPhysical()
        && (formal.universal || actual.universal)) {
        return true;
    }
    if (!formal.typeName.empty() && !actual.typeName.empty()) {
        if (!baseTypesRelated(formal.typeName, actual.typeName)) return false;
        // The same base type under different constraints, which is what an unconstrained
        // formal and a constrained actual are (IEEE 1076-2008 12.5)
        return true;
    }
    if (formal.kind != actual.kind && !(formal.isVector() && actual.isVector())) return false;
    if (formal.kind == VType::INT || formal.kind == VType::REAL) return true;
    if (formal.isVector() && actual.isVector()) {
        if (formal.kwd != actual.kwd) return false;
        if (formal.signing != actual.signing) return false;
        if (formal.elemWidth != actual.elemWidth) return false;
        if (formal.elemp && actual.elemp) return typesMatch(*formal.elemp, *actual.elemp);
    }
    return true;
}

//! Whether two types have one base type, without the conversion an integer literal gets
bool Lowering::sameBaseType(const VType& lhs, const VType& rhs) {
    return typesMatch(lhs, rhs) && typesMatch(rhs, lhs);
}

//! Whether two values of one base type have the same array or record shape. An
//! unconstrained one is left to the later lowering, which reports it if it matters.
bool Lowering::sameShape(const VType& target, const VType& value) {
    if (!target.isConstrained() || !value.isConstrained()) return true;
    if (target.kind == VType::ARRAY && value.kind == VType::ARRAY) {
        if (target.length() != value.length()) return false;
        if (target.elemp && value.elemp) return sameShape(*target.elemp, *value.elemp);
        return true;
    }
    // A scalar's width is part of its type; the type mark already matched
    if ((target.kind == VType::VECTOR && value.kind == VType::VECTOR)
        || (target.kind == VType::RECORD && value.kind == VType::RECORD)) {
        return target.width == value.width;
    }
    return true;
}

//! Whether a value may be assigned to a target of `target`'s base type. A value that has
//! no type of its own (an aggregate, a string literal) takes the target's type; a
//! character literal may only take a character-like one, and only a universal numeric
//! literal converts implicitly.
bool Lowering::valueConforms(const VType& target, const Expr& value, const char* what,
                             bool checkShape) const {
    if (value.kind == Expr::PAREN && value.a) {
        return valueConforms(target, *value.a, what, checkShape);
    }
    if (value.kind == Expr::CHAR_LIT) {
        if (!charLiteralFits(target, value.charValue)) {
            value.flp->v3error(std::string{"VHDL: "} + what
                               + " character literal does not have the target's type.");
            return false;
        }
        return true;
    }
    if (target.typeName.empty()) return true;
    // A concatenation takes its result type from the target context, so only the
    // target category matters here (IEEE 1076-2008 9.2.5)
    if (value.kind == Expr::BINARY && value.text == "&") {
        if (!target.isVector()) {
            value.flp->v3error(std::string{"VHDL: "} + what + " does not have the target's type.");
            return false;
        }
        return true;
    }
    VType source;
    if (actualType(value, source) && !source.typeName.empty()) {
        // A universal value takes any integer or real type, but not a physical type
        // (IEEE 1076-2008 9.3.6)
        if ((source.universal || target.universal) && typesMatch(target, source)) return true;
        // std_logic_arith declares each arithmetic operator on unsigned and signed operands,
        // unary ones too, with a std_logic_vector result as well, which the target then selects
        const bool arithmetic
            = (value.kind == Expr::BINARY
               && (value.text == "+" || value.text == "-" || value.text == "*"))
              || (value.kind == Expr::UNARY
                  && (value.text == "+" || value.text == "-" || value.text == "abs"));
        if (usesStd("std_logic_arith") && arithmetic
            && (source.typeName == "unsigned" || source.typeName == "signed")
            && target.isPredefinedVector() && target.signing == VSigning::NOSIGN
            && target.kwd == VBasicDTypeKwd::LOGIC) {
            return true;
        }
        // std_logic is the resolved subtype of std_ulogic (IEEE 1164)
        if (!baseTypesRelated(source.typeName, target.typeName)) {
            value.flp->v3error(std::string{"VHDL: "} + what + " of type '" + source.typeName
                               + "' does not have the target's base type '" + target.typeName
                               + "'.");
            return false;
        }
        // Only a simple designator has a width this pass can trust: a call or a
        // conversion is constrained by its context, and an operator result carries no
        // declared bounds. A name that is a function called without parentheses is a call.
        const bool bareCall = value.kind == Expr::NAME && !m_scope.count(value.text)
                              && m_subprograms.count(value.text);
        const bool sized = checkShape && !m_maybeDead && !bareCall
                           && (value.kind == Expr::NAME || value.kind == Expr::SELECTED
                               || value.kind == Expr::SLICE);
        if (sized && !sameShape(target, source)) {
            value.flp->v3error(std::string{"VHDL: "} + what + " of type '" + source.typeName
                               + "' does not have the target's length.");
            return false;
        }
        return true;
    }
    VType::Kind sourceKind;
    if (!actualKind(value, sourceKind)) return true;
    // A bare enumeration literal is typed by the target. Reject one that the target
    // type does not declare; a shared literal name stays a valid choice (IEEE 1076-2008
    // 12.5)
    if (target.kind == VType::ENUM && value.kind == Expr::NAME && !target.declares(value.text)
        && (m_enumConsts.count(value.text) || m_ambiguousLiterals.count(value.text))) {
        value.flp->v3error(std::string{"VHDL: "} + what
                           + " uses an enumeration literal of another type.");
        return false;
    }
    // A literal with a unit that the design declares is of some physical type
    if (!kindAccepts(target.kind, sourceKind)
        || (value.kind == Expr::PHYS_LIT && !target.isPhysical())) {
        value.flp->v3error(std::string{"VHDL: "} + what + " does not have the target's type.");
        return false;
    }
    return true;
}

//! Whether an operator that no visible declaration defines takes operands of these types
bool Lowering::operatorConforms(const Expr& expr) const {
    const std::string& op = expr.text;
    // One whose body is not read yet may be the operator that is called
    for (const SubprogramRef* const refp : visibleSubprograms(op)) {
        if (!refp->declp->hasBody) return true;
    }
    const auto isBit = [](const VType& type) {
        return type.kind == VType::BIT
               || (type.kind == VType::LOGIC && type.typeName != "boolean");
    };
    VType lhs;
    if (!actualType(*expr.a, lhs)) return true;
    if (expr.kind == Expr::UNARY) {
        if (op != "?\?" || isBit(lhs)) return true;
        expr.flp->v3error("VHDL: operator '" + op + "' is not defined for type '" + lhs.typeName
                          + "' (IEEE 1076-2008 9.2.9).");
        return false;
    }
    VType rhs;
    if (!actualType(*expr.b, rhs)) return true;
    const auto isNumber
        = [](const VType& type) { return type.kind == VType::INT || type.kind == VType::REAL; };
    bool conforms = true;
    if (op[0] == '?') {
        conforms = lhs.isVector() || rhs.isVector() || (isBit(lhs) && isBit(rhs));
    } else if (op[0] == '<' || op[0] == '>') {
        conforms = lhs.kind != VType::RECORD;
    } else if (isNumber(lhs) && isNumber(rhs)) {
        const bool same = lhs.kind == rhs.kind && sameBaseType(lhs, rhs);
        const auto scales = [](const VType& type) {
            return !type.isPhysical() && (type.kind == VType::REAL || type.typeName == "integer");
        };
        const bool universal = lhs.universal && rhs.universal;
        if (op == "+" || op == "-") {
            conforms = same;
        } else if (op == "*") {
            conforms = lhs.isPhysical()   ? scales(rhs)
                       : rhs.isPhysical() ? scales(lhs)
                                          : same || universal;
        } else if (op == "/") {
            conforms = same || (lhs.isPhysical() ? scales(rhs) : universal);
        } else if (op == "mod" || op == "rem") {
            // ieee.math_real declares "mod" for real operands
            conforms = same && (lhs.isInt() || (op == "mod" && usesStd("math_real")));
        }
    }
    if (!conforms) {
        expr.flp->v3error("VHDL: operator '" + op + "' is not defined for operands of type '"
                          + lhs.typeName + "' and '" + rhs.typeName + "' (IEEE 1076-2008 9.2).");
    }
    return conforms;
}

//! Whether an attribute that is a function of a value takes its parameter
bool Lowering::attributeConforms(const Expr& expr) const {
    if (!expr.a || expr.a->kind != Expr::NAME || expr.args.size() != 1 || !expr.args[0]) {
        return true;
    }
    VType type;
    if (expr.text == "val") {
        type = intType(expr.flp);
        type.universal = true;
    } else if (expr.text != "image" && expr.text != "pos" && expr.text != "succ"
               && expr.text != "pred" && expr.text != "leftof" && expr.text != "rightof") {
        return true;
    } else {
        TypeSpec spec;
        spec.flp = expr.flp;
        spec.mark = expr.a->text;
        if (!formalType(spec, type)) return true;
    }
    return valueConforms(type, *expr.args[0], "attribute parameter", false);
}

//! Whether the operand of a qualified expression has the type of the mark
bool Lowering::qualifiedConforms(const Expr& expr) const {
    TypeSpec spec;
    spec.flp = expr.flp;
    spec.mark = expr.text;
    VType type;
    return !formalType(spec, type) || valueConforms(type, *expr.a, "qualified operand", false);
}

//! Whether every part of an expression that is folded, not lowered, has a value of the type
//! it needs
bool Lowering::partsConform(const Expr& expr) const {
    const TypeMemo memo{*this, expr};
    if ((expr.kind == Expr::BINARY || expr.kind == Expr::UNARY)
        && userOperators(expr, nullptr).empty() && !operatorConforms(expr)) {
        return false;
    }
    if (expr.kind == Expr::ATTR && !attributeConforms(expr)) return false;
    if (expr.kind == Expr::QUAL && !qualifiedConforms(expr)) return false;
    const auto conforms = [&](const ExprP& exprp) { return !exprp || partsConform(*exprp); };
    return conforms(expr.a) && conforms(expr.b)
           && std::all_of(expr.args.begin(), expr.args.end(), conforms);
}

//! Check the type of each literal a function returns, as a call lowers only the statements
//! its actuals reach
void Lowering::checkReturns(const SubprogramRef& ref) const {
    // This only reports, once
    if (Speculation::active() || !m_checkedReturns.insert(ref.declp).second) return;
    VType type;
    if (!formalType(ref.declp->returnType, type, &declaredScope(ref))) return;
    const std::function<void(const std::vector<StmtP>&)> visit
        = [&](const std::vector<StmtP>& stmts) {
              for (const StmtP& stmtp : stmts) {
                  if (stmtp->kind == Stmt::RETURN && stmtp->value) {
                      switch (stmtp->value->kind) {
                      case Expr::INT_LIT:
                      case Expr::REAL_LIT:
                      case Expr::PHYS_LIT:
                      case Expr::CHAR_LIT:
                      case Expr::BITS_LIT:
                      case Expr::STRING_LIT:
                      case Expr::TRUE_LIT:
                      case Expr::FALSE_LIT:
                          valueConforms(type, *stmtp->value, "return value", false);
                          break;
                      default: break;
                      }
                  }
                  visit(stmtp->body);
                  for (const auto& branch : stmtp->branches) visit(branch.second);
                  for (const auto& item : stmtp->caseItems) visit(item.second);
              }
          };
    visit(ref.declp->body);
}

//! Lower a value for a target of the given type: null, with a diagnostic, for one of another
//! type or length. `dead` tells that the value may never be evaluated.
AstNodeExpr* Lowering::lowerValue(const Expr& value, const VType& target, const char* what,
                                  bool dead) {
    VL_RESTORER(m_maybeDead);
    m_maybeDead += dead;
    const TypeMemo memo{*this, value};  // The checks need the types the lowering infers
    AstNodeExpr* const valuep = lowerExpr(value, &target);
    if (!valuep) return nullptr;
    if (!valueConforms(target, value, what, false)) {
        valuep->deleteTree();
        return nullptr;
    }
    checkLength(target, value, valuep, what);
    return resizeExpr(valuep, target, value.flp);
}

//! Check that a lowered value has the length of its target. Its width is the length it has,
//! whatever expression gives it.
void Lowering::checkLength(const VType& target, const Expr& value, const AstNodeExpr* valuep,
                           const char* what) const {
    if (m_maybeDead || !(target.isVector() || target.kind == VType::RECORD) || !target.dtp
        || target.width <= 0 || isPaddedString(valuep)) {
        return;
    }
    const bool isNull = isNullDType(valuep->dtypep());
    // Arrays of arrays of one width may still differ in shape
    VType source;
    if (!isNull && valuep->width() == target.width
        && (target.kind != VType::ARRAY || !typeOfDesignator(value, source)
            || sameShape(target, source))) {
        return;
    }
    m_designp->lengthErrors.push_back(
        {m_modp, value.flp,
         std::string{"VHDL: "} + what
             + " does not have the target's length (IEEE 1076-2008 9.3.6)."});
}

//! Whether the bounds of a range have one type, which is discrete unless the range defines or
//! constrains a real type (IEEE 1076-2008 5.2.1, 5.3.2.2)
bool Lowering::rangeConforms(const Expr& left, const Expr& right, bool discrete) const {
    VType leftType;
    VType rightType;
    VType::Kind leftKind;
    VType::Kind rightKind;
    bool conforms = true;
    if (actualType(left, leftType) && actualType(right, rightType)) {
        conforms
            = sameBaseType(leftType, rightType) && !(discrete && leftType.kind == VType::REAL);
    } else if (actualKind(left, leftKind) && actualKind(right, rightKind)) {
        conforms = kindAccepts(leftKind, rightKind);
    }
    if (!conforms) {
        left.flp->v3error(
            "VHDL: the bounds of a range do not have one discrete type (IEEE 1076-2008 5.3.2.2).");
    }
    return conforms;
}

//! Whether the choices of a case or selected assignment have the selector's type
bool Lowering::choicesConform(const VType& selType, const std::vector<ExprP>& choices) const {
    if (selType.typeName.empty()) return true;  // Only the packed form is known
    return std::all_of(choices.begin(), choices.end(), [&](const ExprP& choicep) {
        if (!choicep || (choicep->kind == Expr::NAME && m_types.count(choicep->text))) return true;
        // A slice without a prefix is a range
        if (choicep->kind == Expr::SLICE && !choicep->a) {
            return valueConforms(selType, *choicep->b, "choice", false)
                   && valueConforms(selType, *choicep->c, "choice", false);
        }
        return valueConforms(selType, *choicep, "choice", false);
    });
}

//! Whether a type conversion relates its target and operand. Arrays convert to arrays with
//! the same element type, numeric types to numeric types, and a subtype to its base; a
//! conversion between unrelated types is an error (IEEE 1076-2008 9.3.6).
bool Lowering::conversionRelated(const VType& target, const VType& source) {
    const bool targetNumeric = target.kind == VType::INT || target.kind == VType::REAL;
    const bool sourceNumeric = source.kind == VType::INT || source.kind == VType::REAL;
    if (targetNumeric && sourceNumeric) {
        // The predefined numeric types convert among themselves; a physical type only
        // converts to itself (IEEE 1076-2008 9.3.6)
        if (!target.isPhysical() && !source.isPhysical()) return true;
        return !target.typeName.empty() && target.typeName == source.typeName;
    }
    // An enumeration converts to and from its position number
    if ((target.kind == VType::ENUM && source.kind == VType::INT)
        || (target.kind == VType::INT && source.kind == VType::ENUM)) {
        return true;
    }
    if (target.typeName == "character" && source.kind == VType::INT) return true;
    if (target.isVector() && source.isVector()) return true;
    if (!target.typeName.empty() && !source.typeName.empty()) {
        if (baseTypesRelated(target.typeName, source.typeName)) return true;
    }
    // A literal or aggregate has no type of its own; the mark types it
    return source.typeName.empty();
}

//! Whether two operands of a logical operator have the same element type. VHDL allows
//! an array and a scalar of its element type, and a character literal is an element of
//! either a logic or a bit array (IEEE 1076-2008 9.2.2).
bool Lowering::logicalOperandsConform(const Expr& a, const Expr& b, const VType& aLowered,
                                      const VType& bLowered) const {
    // A comparison expression lowers to a logic bit but is a boolean; prefer the VHDL
    // type where the expression has one, and fall back to the lowered dtype otherwise
    VType aTyped;
    VType bTyped;
    const VType& aType = actualType(a, aTyped) ? aTyped : aLowered;
    const VType& bType = actualType(b, bTyped) ? bTyped : bLowered;
    const auto nonLogical = [](const VType& type) {
        return type.kind == VType::INT || type.kind == VType::REAL || type.kind == VType::ENUM
               || type.kind == VType::FILE || type.kind == VType::LINE;
    };
    if (nonLogical(aType) || nonLogical(bType)) {
        a.flp->v3error("VHDL: logical operator operand is not a logic or bit value.");
        return false;
    }
    // Two arrays must be of the same VHDL array type, not merely of the same element
    // kind: unsigned and std_logic_vector are unrelated (IEEE 1076-2008 9.2.2)
    if (aType.isVector() && bType.isVector() && !aType.typeName.empty() && !bType.typeName.empty()
        && !arrayBaseTypesRelated(aType.typeName, bType.typeName)) {
        a.flp->v3error("VHDL: logical operator operands do not have the same base type.");
        return false;
    }
    // boolean and std_logic are distinct enumeration types; a character literal is an
    // element of the logic or bit type beside it, never a boolean
    if ((a.kind == Expr::CHAR_LIT && bType.typeName == "boolean")
        || (b.kind == Expr::CHAR_LIT && aType.typeName == "boolean")) {
        a.flp->v3error("VHDL: logical operator operands do not have the same element type.");
        return false;
    }
    const auto elementName = [](const VType& type) -> std::string {
        if (type.kind == VType::ARRAY && type.elemp) return type.elemp->typeName;
        if (type.kind == VType::VECTOR) {
            return type.kwd == VBasicDTypeKwd::BIT ? "bit" : "std_ulogic";
        }
        return type.typeName;
    };
    // A character literal is a logic or bit element, whichever the other operand needs
    const std::string aName = a.kind == Expr::CHAR_LIT ? "" : elementName(aType);
    const std::string bName = b.kind == Expr::CHAR_LIT ? "" : elementName(bType);
    if (!aName.empty() && !bName.empty() && !baseTypesRelated(aName, bName)) {
        a.flp->v3error("VHDL: logical operator operands do not have the same element type.");
        return false;
    }
    return true;
}

//! Whether two operands of a relational operator have related base types. A numeric
//! vector compares with an integer only where a package defines that operator; a scalar
//! logic value and a number are unrelated (IEEE 1076-2008 9.2.3, 12.5).
bool Lowering::relationalOperandsConform(const Expr& a, const Expr& b) const {
    VType aType;
    VType bType;
    const bool aKnown = actualType(a, aType);
    const bool bKnown = actualType(b, bType);
    if (a.kind == Expr::CHAR_LIT || b.kind == Expr::CHAR_LIT) {
        // A character literal compares with a logic/bit scalar, a character, or an
        // enumeration type that declares it (IEEE 1076-2008 9.2.3, 12.5)
        if (a.kind == Expr::CHAR_LIT && b.kind == Expr::CHAR_LIT) return true;
        const Expr& literal = a.kind == Expr::CHAR_LIT ? a : b;
        const Expr& other = a.kind == Expr::CHAR_LIT ? b : a;
        const bool otherKnown = a.kind == Expr::CHAR_LIT ? bKnown : aKnown;
        const VType& otherType = a.kind == Expr::CHAR_LIT ? bType : aType;
        // An element of a string loses the character type name in the packed model; its
        // declared array still says every element is a character
        bool characterElement = false;
        if ((other.kind == Expr::INDEX || other.kind == Expr::SLICE) && other.a) {
            VType prefixType;
            if (typeOfDesignator(*other.a, prefixType)) {
                characterElement = prefixType.kind == VType::ARRAY && prefixType.elemWidth == 8
                                   && (!prefixType.elemp || prefixType.elemp->typeName.empty()
                                       || prefixType.elemp->typeName == "character");
            }
        }
        if (otherKnown && !characterElement && !charLiteralFits(otherType, literal.charValue)) {
            literal.flp->v3error("VHDL: relational operator compares a character with "
                                 "an unrelated type.");
            return false;
        }
        return true;
    }
    if (!aKnown || !bKnown) return true;
    const bool aNumeric = aType.kind == VType::INT || aType.kind == VType::REAL;
    const bool bNumeric = bType.kind == VType::INT || bType.kind == VType::REAL;
    if (aNumeric && bNumeric) {
        if (aType.kind != bType.kind) {
            a.flp->v3error("VHDL: relational operator compares a real with an integer.");
            return false;
        }
        if (!sameBaseType(aType, bType)) {
            a.flp->v3error("VHDL: relational operator operands do not have the same base type.");
            return false;
        }
        return true;
    }
    if (aNumeric || bNumeric) {
        const VType& other = aNumeric ? bType : aType;
        if (other.isVector()) {
            const bool numericVector = other.typeName == "unsigned" || other.typeName == "signed"
                                       || other.typeName == "u_unsigned"
                                       || other.typeName == "u_signed";
            if (numericVector) return true;
            const bool logicVector
                = other.typeName == "std_logic_vector" || other.typeName == "std_ulogic_vector";
            if (logicVector
                && (usesStd("std_logic_arith") || usesStd("std_logic_unsigned")
                    || usesStd("std_logic_signed") || usesStd("numeric_std_unsigned")
                    || usesStd("numeric_std_signed"))) {
                return true;
            }
            if (other.typeName.empty()) return true;
        }
        a.flp->v3error("VHDL: relational operator operands do not have the same base type.");
        return false;
    }
    if (aType.isVector() && bType.isVector()) {
        // std_logic_arith declares comparisons between its signed and unsigned
        // vectors, and between either and an integer; numeric_std does not
        const auto numericVector = [](const std::string& name) {
            return name == "unsigned" || name == "signed" || name == "u_unsigned"
                   || name == "u_signed";
        };
        if (numericVector(aType.typeName) && numericVector(bType.typeName)
            && (usesStd("std_logic_arith") || usesStd("std_logic_unsigned")
                || usesStd("std_logic_signed"))) {
            return true;
        }
        // std_logic_arith's arithmetic also returns a std_logic_vector, as the context asks
        const auto isArithmetic = [](const Expr& expr) {
            return expr.kind == Expr::BINARY
                   && (expr.text == "+" || expr.text == "-" || expr.text == "*");
        };
        if (usesStd("std_logic_arith")
            && ((isArithmetic(a) && numericVector(aType.typeName))
                || (isArithmetic(b) && numericVector(bType.typeName)))) {
            return true;
        }
        // Otherwise both operands must be of one VHDL array type (or closely related
        // logic subtypes); std_logic_vector and unsigned are unrelated (IEEE 1076-2008
        // 9.2.3)
        if (!aType.typeName.empty() && !bType.typeName.empty()
            && !baseTypesRelated(aType.typeName, bType.typeName)) {
            a.flp->v3error("VHDL: relational operator operands do not have the same base type.");
            return false;
        }
        return true;
    }
    if (aType.isVector() || bType.isVector()) {
        a.flp->v3error("VHDL: relational operator compares an array with a scalar.");
        return false;
    }
    if (!aType.typeName.empty() && !bType.typeName.empty()
        && !baseTypesRelated(aType.typeName, bType.typeName)) {
        a.flp->v3error("VHDL: relational operator operands do not have the same base type.");
        return false;
    }
    return true;
}

//! Whether every actual of a call can be associated with the formal it fills. A caller asks
//! only to choose between declarations that already accept the actuals' count and names.
bool Lowering::formalsAccept(const Expr& call, const SubprogramRef& ref) const {
    const std::vector<std::pair<const FormalDecl*, std::string>> slots = formalSlots(*ref.declp);
    const ScopeSave& scope = declaredScope(ref);  // Where the marks of the formals are written
    std::size_t positional = 0;
    for (std::size_t i = 0; i < call.actualCount(); ++i) {
        const Expr* const actualp = call.actualp(i);
        if (!actualp) return true;
        const std::string formal = i < call.formalNames.size() ? call.formalNames[i] : "";
        const FormalDecl* formalp = nullptr;
        if (formal.empty()) {
            if (positional >= slots.size()) return true;
            formalp = slots[positional++].first;
        } else {
            for (const auto& slot : slots) {
                if (slot.second == formal) formalp = slot.first;
            }
            if (!formalp) return true;
        }
        VType aType;
        VType fType;
        const bool formalKnown = formalType(formalp->type, fType, &scope);
        // A character literal is an overloaded enumeration literal whose type comes from
        // its context (IEEE 1076-2008 9.3.2, 5.2.2.1), so only a formal that can take one
        // accepts this actual
        if (actualp->kind == Expr::CHAR_LIT) {
            if (!formalKnown || charLiteralFits(fType, actualp->charValue)) { continue; }
            return false;
        }
        if (formalKnown && actualType(*actualp, aType)) {
            if (!typesMatch(fType, aType)) return false;
            continue;
        }
        VType::Kind aKind;
        if (!formalKnown || !actualKind(*actualp, aKind)) continue;
        if (!kindAccepts(fType.kind, aKind)) return false;
    }
    return true;
}

//! Whether every known actual has exactly the base type of its formal, which picks one
//! declaration when the category-level test left several.
bool Lowering::formalsExact(const Expr& call, const SubprogramRef& ref) const {
    const std::vector<std::pair<const FormalDecl*, std::string>> slots = formalSlots(*ref.declp);
    const ScopeSave& scope = declaredScope(ref);
    std::size_t positional = 0;
    for (std::size_t i = 0; i < call.actualCount(); ++i) {
        const Expr* const actualp = call.actualp(i);
        if (!actualp) return false;
        const std::string formal = i < call.formalNames.size() ? call.formalNames[i] : "";
        const FormalDecl* formalp = nullptr;
        if (formal.empty()) {
            if (positional >= slots.size()) return false;
            formalp = slots[positional++].first;
        } else {
            for (const auto& slot : slots) {
                if (slot.second == formal) formalp = slot.first;
            }
            if (!formalp) return false;
        }
        VType aType;
        VType fType;
        if (!actualType(*actualp, aType) || !formalType(formalp->type, fType, &scope))
            return false;
        if (!typesMatch(fType, aType)) return false;
    }
    return true;
}

//! Whether a user declaration of a call's name hides the standard function of that name.
//! It does when it takes the actuals; a name that no standard function has always does.
//! Otherwise the call is the standard function's (IEEE 1076-2008 12.5), as an overload
//! like numeric_std's to_unsigned or resize does not take a call meant for the standard one.
bool Lowering::userDeclarationShadows(const Expr& call) const {
    const std::string& name = call.a->text;
    if (!isIntrinsic(name) && !isConversion(name) && !isFixedFunction(name)
        && !isToStringFunction(name)) {
        return true;
    }
    for (const SubprogramRef* const refp : visibleSubprograms(name)) {
        std::string why;
        if (subprogramMatches(call, *refp->declp, why) && formalsAccept(call, *refp)) {
            return true;
        }
    }
    return false;
}

//! Whether a call is one of a function of the standard libraries, and not of a declaration of the
//! design that has its name and takes the actuals
bool Lowering::callsLibrary(const Expr& call) const {
    if (call.a->kind == Expr::SELECTED) {
        std::string packageName;
        return !packageNameOf(*call.a->a, packageName)
               && (call.a->a->text == "math_real" || call.a->a->text == "standard");
    }
    const std::vector<const SubprogramRef*> visible = visibleSubprograms(call.a->text);
    return std::none_of(visible.begin(), visible.end(), [&](const SubprogramRef* const refp) {
        std::string why;
        return subprogramMatches(call, *refp->declp, why) && formalsAccept(call, *refp);
    });
}

//! Whether an expression is a call or an operator, whose declaration its result type may pick
bool Lowering::choosesByResult(const Expr& expr) const {
    const Expr* exprp = &expr;
    while (exprp->kind == Expr::PAREN && exprp->a) exprp = exprp->a.get();
    if (exprp->kind == Expr::BINARY || exprp->kind == Expr::CALL) return true;
    if (exprp->kind == Expr::NAME) return !visibleSubprograms(exprp->text).empty();
    return exprp->kind == Expr::INDEX && exprp->a
           && (exprp->a->kind == Expr::SELECTED || !visibleSubprograms(exprp->a->text).empty());
}

//! The base type of a mark as the context of an expression that needs one to pick a
//! declaration, or to take a literal of logic characters as others; null for any other.
//! The type may leave the bounds open.
const VType* Lowering::baseContext(const Expr& expr, const TypeSpec& mark, VType& base,
                                   const ScopeSave* scopep) const {
    const Expr* exprp = &expr;
    while (exprp->kind == Expr::PAREN && exprp->a) exprp = exprp->a.get();
    // The null string has no characters to take
    const bool literal = (exprp->kind == Expr::BITS_LIT || exprp->kind == Expr::STRING_LIT)
                         && !exprp->spelling.empty();
    if (!(literal || choosesByResult(expr)) || !formalType(mark, base, scopep)) return nullptr;
    return !literal || isCharacterArray(base) || isEnumArray(&base) ? &base : nullptr;
}

//! The user-defined operators an infix or prefix expression may call: their formals take the
//! operands and the context takes their result. An operand without a type of its own, such as
//! an aggregate, leaves the choice to the other one. One whose body is not read yet cannot be
//! called, so it only counts if asked for.
std::vector<const Lowering::SubprogramRef*>
Lowering::userOperators(const Expr& expr, const VType* contextp, bool withoutBody) const {
    std::vector<const SubprogramRef*> matches;
    if (expr.predefined) return matches;
    const std::vector<const SubprogramRef*> visible = visibleSubprograms(expr.text);
    if (visible.empty() || !expr.a) return matches;
    const std::array<const Expr*, 2> operands{expr.a.get(), expr.b.get()};
    const std::size_t count = expr.b ? 2 : 1;
    std::array<VType, 2> actuals;
    std::array<bool, 2> known{};
    // A literal that only one enumeration declares has that type
    const auto literalType = [&](const Expr& operand, VType& out) {
        const Expr* exprp = &operand;
        while (exprp->kind == Expr::PAREN && exprp->a) exprp = exprp->a.get();
        if (exprp->kind != Expr::NAME || isObject(exprp->text)
            || m_ambiguousLiterals.count(exprp->text)) {
            return false;
        }
        const auto it = m_enumConsts.find(exprp->text);
        return it != m_enumConsts.end() && enumTypeOfDType(it->second->dtypep(), out);
    };
    for (std::size_t i = 0; i < count; ++i) {
        known[i] = actualType(*operands[i], actuals[i]) || literalType(*operands[i], actuals[i]);
    }
    // Two untyped operands are resolvable only when both are sized literals; a
    // pair of conversions or calls keeps its built-in operator.
    const auto sized = [](const Expr* operandp) {
        return operandp && operandp->kind == Expr::BITS_LIT && !operandp->bits.empty();
    };
    // No predefined operator takes two aggregates, which have no type of their own
    const auto aggregate = [](const Expr* operandp) {
        return operandp
               && (operandp->kind == Expr::AGG_POSITIONAL || operandp->kind == Expr::AGG_NAMED);
    };
    if (!known[0] && !known[1] && !(sized(operands[0]) && sized(operands[1]))
        && !(aggregate(operands[0]) && (count == 1 || aggregate(operands[1])))) {
        return matches;
    }
    for (const SubprogramRef* const refp : visible) {
        const SubprogramDecl* const subp = refp->declp;
        if (subp->kind != SubprogramDecl::FUNCTION || !(subp->hasBody || withoutBody)) continue;
        const std::vector<std::pair<const FormalDecl*, std::string>> slots = formalSlots(*subp);
        if (slots.size() != count) continue;
        const ScopeSave& scope = declaredScope(*refp);
        bool takes = true;
        for (std::size_t i = 0; takes && i < count; ++i) {
            VType formal;
            VType::Kind kind;
            takes = formalType(slots[i].first->type, formal, &scope)
                    && (known[i]
                            ? typesMatch(formal, actuals[i])
                            : !actualKind(*operands[i], kind) || kindAccepts(formal.kind, kind));
        }
        VType returnType;
        if (takes && contextp && formalType(subp->returnType, returnType, &scope)) {
            takes = sameBaseType(returnType, *contextp);
        }
        if (takes) matches.push_back(refp);
    }
    return matches;
}

//! A user-defined infix or prefix operator whose formals match the operands
AstNodeExpr* Lowering::lowerUserOperator(const Expr& expr, const VType* contextp, bool& found) {
    std::vector<const SubprogramRef*> matches = userOperators(expr, contextp);
    // A formal's base type has no constraint width, so compare a bit-string literal
    // against the width its full type spec gives.
    const auto otherWidth = [this](const Expr* operandp, const FormalDecl& formal) {
        VType exact;
        return operandp && operandp->kind == Expr::BITS_LIT && !operandp->bits.empty()
               && !isUnconstrainedVectorMark(formal.type) && resolveType(formal.type, exact)
               && exact.width > 0 && exact.width != static_cast<int>(operandp->bits.size());
    };
    matches.erase(std::remove_if(matches.begin(), matches.end(),
                                 [&](const SubprogramRef* const refp) {
                                     const auto slots = formalSlots(*refp->declp);
                                     return otherWidth(expr.a.get(), *slots.front().first)
                                            || otherWidth(expr.b.get(), *slots.back().first);
                                 }),
                  matches.end());
    found = !matches.empty();
    if (!found) return nullptr;
    if (matches.size() > 1) {
        expr.flp->v3error("VHDL: operator '" + expr.text + "' is ambiguous for "
                          + (expr.b ? "these operands." : "this operand."));
        return nullptr;
    }
    Expr call{Expr::CALL};
    call.flp = expr.flp;
    call.text = expr.text;
    call.spelling = expr.spelling;
    call.source = expr.source;
    call.args.push_back(cloneExpr(*expr.a));
    if (expr.b) call.args.push_back(cloneExpr(*expr.b));
    call.serial = expr.serial;
    return lowerFunctionCall(call, contextp, matches.front());
}

void Lowering::captureBaseFor(const SubprogramRef& ref, ScopeSave& base, InlineEnv& env) {
    // An active inlining also captures its bindings
    if (ref.frame >= 0 && m_inlineFrames[ref.frame].envp) {
        env = cloneInlineEnv(*m_inlineFrames[ref.frame].envp);
    }
    base = declaredScope(ref);
    // The signals of the parent are variables of another module
    const bool own = !ref.scopep || ref.scopep == &m_moduleScope
                     || std::any_of(m_localParts.begin(), m_localParts.end(),
                                    [&](const ScopeSave& part) { return &part == ref.scopep; });
    if (!own) {
        base.scope.clear();
        base.aliases.clear();
    }
}

void Lowering::hideFormals(const SubprogramDecl& subp) {
    for (const FormalDecl& formal : subp.formals) {
        for (const auto& name : formal.names) hideOuterName(name.first);
    }
}

const Lowering::ScopeSave& Lowering::declaredScope(const SubprogramRef& ref) const {
    if (ref.frame >= 0) return m_inlineFrames[ref.frame].liveScope;
    if (ref.unit.empty()) return *ref.scopep;
    return ref.unit == m_unitName ? m_moduleScope : packageScope(ref.unit);
}

Lowering::InlineEnv Lowering::cloneInlineEnv(const InlineEnv& env) {
    InlineEnv out;
    for (const auto& entry : env) {
        out[entry.first] = entry.second;
        if (entry.second.exprp) out[entry.first].exprp = entry.second.exprp->cloneTree(false);
    }
    return out;
}

void Lowering::deleteInlineEnv(InlineEnv& env) {
    for (auto& entry : env) {
        if (entry.second.exprp) entry.second.exprp->deleteTree();
    }
    env.clear();
}

AstNodeExpr* Lowering::inlineBinding(FileLine* flp, const std::string& name, bool write) const {
    const InlineEnv& bindings = activeEnv();
    const auto it = bindings.find(name);
    if (it == bindings.end()) return nullptr;
    const InlineBinding& binding = it->second;
    // A force or a release may target a signal parameter of mode in (IEEE 1076-2008 10.5.2.1)
    if (write && !binding.lvalue && !m_forcing) {
        flp->v3error("VHDL: cannot assign to formal argument '" + name + "'.");
        return nullptr;
    }
    if (!write && !binding.readable) {
        flp->v3error("VHDL: out mode parameter '" + name
                     + "' may not be read before the procedure returns.");
        return nullptr;
    }
    AstNodeExpr* const clonep = binding.nodep()->cloneTree(false);
    if (binding.lvalue || m_forcing) {
        // Only the designated object is read or written; an index or slice expression
        // inside the designator is read whichever way the designator goes
        const AstBitsToRealD* const realp = VN_CAST(clonep, BitsToRealD);
        AstNodeExpr* const objectp = realp ? realp->lhsp() : clonep;
        if (AstVarRef* const refp = VN_CAST(objectp->baseFromp(true), VarRef)) {
            refp->access(write ? VAccess::WRITE : VAccess::READ);
        }
    }
    return clonep;
}

void Lowering::bindName(InlineEnv& env, const std::string& name, InlineBinding&& binding) {
    InlineBinding& slot = env[name];
    if (slot.exprp) slot.exprp->deleteTree();
    slot = std::move(binding);
}

//! Whether a mark is a predefined vector type written without bounds
static bool isPredefinedUnconstrained(const TypeSpec& spec) {
    const std::string& mark = spec.mark;
    return !spec.hasRange && spec.constraintMark.empty() && spec.indexConstraints.empty()
           && (mark == "std_logic_vector" || mark == "std_ulogic_vector" || mark == "bit_vector"
               || mark == "unsigned" || mark == "signed" || mark == "u_unsigned"
               || mark == "u_signed");
}

//! Take the bounds of each level of an array that `formalType` has. One that it leaves open keeps
//! those of the actual (IEEE 1076-2008 5.3.2.2). Returns whether it has those of the outer level.
static bool takeArrayBounds(const VType& formalType, VType& type) {
    if (!type.isVector() || !formalType.isVector()) return false;
    const bool own = formalType.dtp && formalType.length() == type.length();
    if (own) type.takeBounds(formalType);
    if (type.elemp && formalType.elemp) {
        VType element = *formalType.elemp;
        if (!element.isConstrained() || element.width != type.elemWidth) {
            element = *type.elemp;
            takeArrayBounds(*formalType.elemp, element);
        }
        type.elemp = std::make_shared<VType>(element);
    }
    return own;
}

//! Give the binding of a formal what its type says, rather than the value. Returns whether that is
//! the bounds of an array.
bool Lowering::takeFormalType(const VType& formalType, bool named, VType& type) {
    if (!formalType.isVector()) {
        // A scalar formal keeps its declared subtype: case coverage and attributes see
        // the formal's bounds, not the actual's narrower ones. A record formal with
        // unconstrained elements takes their bounds from an actual that is a name.
        const bool open
            = named && formalType.kind == VType::RECORD && formalType.width != type.width;
        if (!open) type = formalType;
        return false;
    }
    return takeArrayBounds(formalType, type);
}

//! Resolve the types of the formals and lower the defaults of those without an actual, in
//! the scope the subprogram is declared in
bool Lowering::evalFormalDecls(const SubprogramDecl& sub, const std::set<std::string>& given,
                               const ScopeSave& base, InlineEnv& env,
                               std::map<const FormalDecl*, VType>& types, InlineEnv& defaults) {
    const ScopeGuard guard{*this};
    restoreScope(base);
    VL_RESTORER(m_inlinep);
    m_inlinep = &env;
    for (const FormalDecl& formal : sub.formals) {
        for (const auto& name : formal.names) {
            if (given.count(name.first)) {
                VType type;
                if (!types.count(&formal) && !isPredefinedUnconstrained(formal.type)
                    && resolveType(formal.type, type)) {
                    types[&formal] = type;
                }
                continue;
            }
            // resolveCall matched the call, so a formal without an actual has a default
            UASSERT_OBJ(formal.init, formal.flp, "Formal without an actual or a default");
            // An aggregate or a literal default takes its shape from the formal's own type
            VType formalType;
            const bool resolved
                = !isPredefinedUnconstrained(formal.type) && resolveType(formal.type, formalType);
            const bool constrained = resolved && formalType.isConstrained();
            if (constrained && !valueConforms(formalType, *formal.init, "default value")) {
                return false;
            }
            const bool aggregateInit = formal.init->kind == Expr::AGG_POSITIONAL
                                       || formal.init->kind == Expr::AGG_NAMED
                                       || formal.init->kind == Expr::AGG_OTHERS;
            const bool literalInit = formal.init->kind == Expr::BITS_LIT;
            const bool typed = (aggregateInit || literalInit) && constrained;
            VType base;
            AstNodeExpr* const initp = lowerExpr(
                *formal.init, typed ? &formalType : baseContext(*formal.init, formal.type, base));
            if (!initp) return false;
            InlineBinding binding{initp, false, true, VType{}, nullptr};
            binding.type = typed ? formalType
                           : formal.type.mark == "string"
                               ? stringType(formal.flp, initp->width() / 8)
                           : isLiteralSizedVector(formal.type, formal.init.get())
                               ? sizedLiteralType(formal.flp, formal.type.mark, valueWidth(initp))
                               : typeOfLowered(*formal.init, initp);
            if (constrained || (resolved && formalType.isVector())) {
                takeFormalType(formalType, false, binding.type);
            }
            bindName(defaults, name.first, std::move(binding));
        }
    }
    return true;
}

//! Bind the actuals of a call, or the defaults of the formals without one, over the bindings
//! the callee captures; `base` is the scope its declaration is written in. For a body that runs as
//! statements, `copiesp` takes the variables that stand for the actuals, and their first values
//! become pending statements. For one that is evaluated, each has a constant as its value, and
//! `backsp` takes where those of the modes out and inout go.
bool Lowering::bindSubprogramFormals(const Expr& call, const SubprogramDecl& sub,
                                     const ScopeSave& base, InlineEnv& env, Copies* copiesp,
                                     EvalBacks* backsp) {
    const bool lvalueFormals = sub.kind == SubprogramDecl::PROCEDURE;
    std::vector<std::pair<const FormalDecl*, std::string>> slots;
    for (const FormalDecl& formal : sub.formals)
        for (const auto& name : formal.names) slots.emplace_back(&formal, name.first);
    std::size_t positional = 0;
    for (std::size_t i = 0; i < call.args.size(); ++i)
        if (i >= call.formalNames.size() || call.formalNames[i].empty()) ++positional;
    if (positional > slots.size()) {
        unsupportedError(call.flp, "more actuals than formals in call to '" + sub.name + "'");
        return false;
    }
    std::set<std::string> given;  // Formals with an actual
    for (std::size_t s = 0; s < positional; ++s) given.insert(slots[s].second);
    given.insert(call.formalNames.begin(), call.formalNames.end());
    // The marks and defaults of the formals are written in the declaration, so its scope
    // gives them their meaning; only the actuals belong to the caller
    std::map<const FormalDecl*, VType> formalTypes;
    InlineEnv defaults;
    if (!evalFormalDecls(sub, given, base, env, formalTypes, defaults)) {
        deleteInlineEnv(defaults);
        return false;
    }
    for (auto& entry : defaults) {
        if (copiesp) {
            copyActual(entry.first, entry.second, PortMode::IN, nullptr, *copiesp);
        } else if (!evalFormal(call, entry.second, PortMode::IN, EvalPlace{}, *backsp)) {
            entry.second.exprp = nullptr;
            deleteInlineEnv(defaults);
            return false;
        }
        bindName(env, entry.first, std::move(entry.second));
        entry.second.exprp = nullptr;
    }
    // The actuals are evaluated in the order of the formals, as GHDL does for a procedure
    std::vector<std::size_t> order(call.args.size());
    std::iota(order.begin(), order.end(), 0);
    const auto slotOf = [&](std::size_t i) {
        if (i >= call.formalNames.size() || call.formalNames[i].empty()) return i;
        const auto it = std::find_if(slots.begin(), slots.end(), [&](const auto& slot) {
            return slot.second == call.formalNames[i];
        });
        return static_cast<std::size_t>(it - slots.begin());
    };
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return slotOf(a) < slotOf(b); });
    for (const std::size_t i : order) {
        const bool named = i < call.formalNames.size() && !call.formalNames[i].empty();
        if (named && i < positional) {
            unsupportedError(call.flp, "positional actual after a named one");
            return false;
        }
        const std::string formalName = named ? call.formalNames[i] : slots[i].second;
        const FormalDecl* formalp = nullptr;
        for (const auto& slot : slots)
            if (slot.second == formalName) {
                formalp = slot.first;
                break;
            }
        if (!formalp) {
            unsupportedError(call.flp,
                             "no formal named '" + formalName + "' in '" + sub.name + "'");
            return false;
        }
        if (!lvalueFormals && formalp->mode != PortMode::IN) {
            unsupportedError(formalp->flp, "function formal not in mode in");
            return false;
        }
        // Out and inout parameters, and variables, bind the actual's location itself
        const bool asLvalue
            = lvalueFormals
              && (formalp->mode != PortMode::IN || formalp->cls == FormalDecl::VARIABLE);
        const Expr& actual = *call.args[i];
        if (formalp->cls == FormalDecl::SIGNAL
            && (actual.kind == Expr::BINARY || actual.kind == Expr::UNARY
                || actual.kind == Expr::CHAR_LIT || actual.kind == Expr::BITS_LIT)) {
            actual.flp->v3error("VHDL: actual of signal parameter '" + formalName
                                + "' is not the name of a signal (IEEE 1076-2008 4.2.2.1).");
            return false;
        }
        VType formalType;
        const std::string& formalMark = formalp->type.mark;
        const bool predefinedUnconstrained = isPredefinedUnconstrained(formalp->type);
        bool haveFormalType = false;
        const auto resolvedIt = formalTypes.find(formalp);
        if (resolvedIt != formalTypes.end()) {
            formalType = resolvedIt->second;
            // An unconstrained formal takes its bounds from the actual: an aggregate names its
            // own range (IEEE 1076-2008 9.3.3.3), while a name brings its own through
            // typeOfDesignator below
            if (!formalType.isConstrained()) constrainAggregateType(actual, formalType);
            haveFormalType = formalType.isConstrained();
        }
        const VType* ctxp = haveFormalType ? &formalType : nullptr;
        // A literal's characters do not say what it is: the formal does
        if (predefinedUnconstrained && actual.kind == Expr::BITS_LIT && !actual.bits.empty()) {
            formalType
                = sizedLiteralType(actual.flp, formalMark, static_cast<int>(actual.bits.size()));
            ctxp = &formalType;
        } else if (formalMark == "string" && !haveFormalType) {
            formalType = openStringType(actual.flp);
            ctxp = &formalType;
        }
        VType pickBase;
        const VType* const pickp
            = ctxp ? ctxp : baseContext(actual, formalp->type, pickBase, &base);
        // An empty literal is the null string, with the value an empty string generic has
        const bool nullString = formalMark == "string" && !asLvalue
                                && actual.kind == Expr::STRING_LIT && actual.spelling.empty();
        // A copy takes the value before the next actual is evaluated, so what the calls in the
        // other ones change does not matter
        VL_RESTORER(m_order);
        if (copiesp) m_order = Order::UNKNOWN;
        EvalPlace place;  // Of a variable that is evaluated
        AstNodeExpr* actualp = nullString ? makeStringConst(actual.flp, "")
                               : backsp && formalp->mode != PortMode::IN ? evalPlace(actual, place)
                               : asLvalue && copiesp ? lowerDesignator(actual, true)
                                                     : lowerExpr(actual, pickp);
        if (!actualp) return false;
        InlineBinding binding{actualp, asLvalue, true, VType{}, nullptr};
        // The actual's VHDL type first: an array's element width and index bounds are gone
        // from its data type, and a formal indexing the actual needs both
        const bool haveActualType = typeOfDesignator(actual, binding.type);
        // A string formal's element is a character whatever the actual is; a null actual
        // has no element to take that width from, and a packed fallback type would give
        // the formal one-bit elements
        if (formalMark == "string"
            && !(haveActualType && binding.type.kind == VType::ARRAY
                 && binding.type.elemWidth == 8)) {
            binding.type = stringType(formalp->flp, actualp->width() / 8);
            const VType valueType = typeOfLowered(actual, actualp);
            if (valueType.elemWidth == 8 && valueType.length() == binding.type.length()) {
                binding.type.takeBounds(valueType);
            } else if (!valueType.hasStaticBounds()) {
                binding.type.setLength(binding.type.length(), true);
            }
        } else if (!haveActualType) {
            if (ctxp) {
                binding.type = *ctxp;
            } else {
                binding.type = typeOfLowered(actual, actualp);
                // The actual is an aggregate or another untyped value: its base type is
                // the formal's, and only its bounds come from the value
                VType formalBase;
                if (this->formalType(formalp->type, formalBase, &base)
                    && !formalBase.typeName.empty()) {
                    binding.type.typeName = formalBase.typeName;
                    binding.type.signing = formalBase.signing;
                    binding.type.kwd = formalBase.kwd;
                }
            }
        }
        const bool ownBounds
            = (haveFormalType || (resolvedIt != formalTypes.end() && formalType.isVector()))
              && takeFormalType(formalType, haveActualType, binding.type);
        if (!ownBounds && !takeOrigin(actual, binding.type)) {
            binding.exprp->deleteTree();
            return false;
        }
        if (copiesp) holdOrigins(binding.type);
        if (backsp) {
            if (!evalFormal(actual, binding, formalp->mode, std::move(place), *backsp)) {
                return false;
            }
        } else if (formalp->cls == FormalDecl::SIGNAL) {
            // The actual itself, so the elements the body leaves alone keep their values (IEEE
            // 1076-2008 4.2.2.3). Reading an out signal formal would see the actual's old value.
            binding.readable = !asLvalue || formalp->mode != PortMode::OUT;
        } else if (binding.type.kind != VType::FILE && binding.type.kind != VType::LINE) {
            copyActual(formalName, binding, formalp->mode, &actual, *copiesp);
        }
        bindName(env, formalName, std::move(binding));
    }
    return true;
}

//! `read`/`hread` take one value of `width` bits from the front of a line and leave
//! the rest of it unread, which is what GHDL and nvc both do
bool fileReadValue(const std::string& line, size_t& pos, int width, bool hex, std::string& bits) {
    const size_t want = hex ? static_cast<size_t>((width + 3) / 4) : static_cast<size_t>(width);
    std::string found;
    size_t i = pos;
    while (found.size() < want && i < line.size()) {
        const char c = line[i];
        const bool ok = hex ? std::isxdigit(static_cast<unsigned char>(c)) != 0
                            : std::strchr("01xXzZwWlLhH-", c) != nullptr;
        if (!ok) break;
        found += c;
        ++i;
    }
    if (found.empty()) return false;
    pos = i;
    bits.clear();
    for (const char c : found) {
        if (!hex) {
            bits += (c == '1' || c == 'H' || c == 'h') ? '1' : '0';
            continue;
        }
        const int v = std::isdigit(static_cast<unsigned char>(c))
                          ? c - '0'
                          : std::tolower(static_cast<unsigned char>(c)) - 'a' + 10;
        for (int b = 3; b >= 0; --b) bits += char('0' + ((v >> b) & 1));
    }
    // The value is right-aligned in the target, so keep its low bits
    if (static_cast<int>(bits.size()) > width) {
        bits.erase(0, bits.size() - static_cast<size_t>(width));
    }
    while (static_cast<int>(bits.size()) < width) bits.insert(bits.begin(), '0');
    return true;
}

bool Lowering::evalFileExpr(const Expr& expr, FileVal& out, FileVals& vals, FileReaders& files) {
    out = FileVal{};
    switch (expr.kind) {
    case Expr::INT_LIT: out.i = expr.intValue; return true;
    case Expr::TRUE_LIT: out.i = 1; return true;
    case Expr::FALSE_LIT: out.i = 0; return true;
    case Expr::BITS_LIT:
        out.bits = expr.bits;
        out.width = static_cast<int>(expr.bits.size());
        return true;
    case Expr::STRING_LIT: out.text = expr.spelling; return true;
    case Expr::NAME: {
        const auto it = vals.find(expr.text);
        if (it != vals.end()) {
            out = it->second;
            return true;
        }
        if (stringConstText(expr.text, out.text)) return true;
        return evalInt(expr, out.i);
    }
    case Expr::PAREN: return evalFileExpr(*expr.a, out, vals, files);
    case Expr::UNARY: {
        FileVal operand;
        if (!evalFileExpr(*expr.a, operand, vals, files)) return false;
        out.i = expr.text == "-" ? -operand.i : operand.i;
        return true;
    }
    case Expr::BINARY: {
        FileVal lhs;
        FileVal rhs;
        if (!evalFileExpr(*expr.a, lhs, vals, files)) return false;
        if (!evalFileExpr(*expr.b, rhs, vals, files)) return false;
        const std::string& op = expr.text;
        if (op == "+") {
            out.i = lhs.i + rhs.i;
        } else if (op == "-") {
            out.i = lhs.i - rhs.i;
        } else if (op == "*") {
            out.i = lhs.i * rhs.i;
        } else if (op == "/" && rhs.i) {
            out.i = lhs.i / rhs.i;
        } else if (op == "mod" && rhs.i) {
            out.i = lhs.i % rhs.i;
        } else {
            return false;
        }
        return true;
    }
    case Expr::INDEX:
        // `endfile(f)`: whether the file has no line left to read
        if (expr.a && expr.a->kind == Expr::NAME && expr.a->text == "endfile"
            && expr.args.size() == 1 && expr.args[0]->kind == Expr::NAME) {
            const auto it = files.find(expr.args[0]->text);
            out.i = it == files.end() || it->second.eof ? 1 : 0;
            return true;
        }
        return false;
    default: return false;
    }
}

bool Lowering::fileAssign(const Stmt& stmt, FileVal& value, FileVals& vals, FileReaders& files) {
    const Expr& target = *stmt.target;
    if (target.kind == Expr::NAME) {
        FileVal& slot = vals[target.text];
        if (!value.bits.empty()) {
            if (!slot.width) slot.width = value.width;
            slot.bits = value.bits;
            return true;
        }
        slot = value;
        return true;
    }
    // An element of an image: it is kept by index, and placed in the packed value
    // once the bounds of the array it belongs to are known
    if (target.kind == Expr::INDEX && target.a && target.a->kind == Expr::NAME
        && target.args.size() == 1 && !value.bits.empty()) {
        FileVal index;
        if (!evalFileExpr(*target.args[0], index, vals, files)) return false;
        FileVal& slot = vals[target.a->text];
        slot.width = static_cast<int>(value.bits.size());
        slot.elems[static_cast<size_t>(index.i)] = value.bits;
        return true;
    }
    unsupportedError(stmt.flp, "assignment target in a subprogram that reads a file");
    return false;
}

bool Lowering::fileCall(const Stmt& stmt, FileVals& vals, FileReaders& files) {
    const Expr& call = *stmt.value;
    // A predefined file operation is written like a call, and parses like an index
    std::string name;
    if (call.kind == Expr::CALL) {
        name = call.text;
    } else if (call.kind == Expr::INDEX && call.a && call.a->kind == Expr::NAME) {
        name = call.a->text;
    }
    if (call.args.size() != 2 || call.args[0]->kind != Expr::NAME
        || call.args[1]->kind != Expr::NAME) {
        unsupportedError(stmt.flp, "file operation with unexpected arguments");
        return false;
    }
    const std::string& file = call.args[0]->text;
    const std::string& var = call.args[1]->text;
    if (name == "readline") {
        const auto it = files.find(file);
        if (it == files.end() || !it->second.in.is_open()) {
            unsupportedError(stmt.flp, "read of a file that is not open");
            return false;
        }
        std::string line;
        if (!std::getline(it->second.in, line)) {
            it->second.eof = true;
            return false;
        }
        it->second.eof = false;
        // A line variable holds the text, and its cursor in i
        FileVal& slot = vals[var];
        slot.text = line;
        slot.i = 0;
        slot.bits.clear();
        return true;
    }
    if (name != "read" && name != "hread") {
        unsupportedError(stmt.flp, "file operation '" + name + "'");
        return false;
    }
    const auto lineIt = vals.find(file);
    if (lineIt == vals.end()) {
        unsupportedError(stmt.flp, "read from a line that was never filled");
        return false;
    }
    // The width is the target's, not the line's: the line holds text only
    const int width = vals[call.args[1]->text].width;
    if (width <= 0) {
        unsupportedError(stmt.flp, "read into a value of unknown width");
        return false;
    }
    std::string bits;
    size_t pos = static_cast<size_t>(lineIt->second.i);
    if (!fileReadValue(lineIt->second.text, pos, width, name == "hread", bits)) {
        unsupportedError(stmt.flp, "read past the end of a line");
        return false;
    }
    lineIt->second.i = static_cast<int64_t>(pos);
    FileVal& slot = vals[call.args[1]->text];
    slot.bits = bits;
    slot.width = width;
    return true;
}

bool Lowering::evalFileStmts(const std::vector<StmtP>& stmts, FileVal& result, bool& returned,
                             bool& exited, FileVals& vals, FileReaders& files) {
    for (const StmtP& stmtp : stmts) {
        if (!stmtp) continue;
        const Stmt& stmt = *stmtp;
        if (stmt.kind == Stmt::RETURN) {
            if (!stmt.value || !evalFileExpr(*stmt.value, result, vals, files)) return false;
            returned = true;
            return true;
        }
        if (stmt.kind == Stmt::VAR_ASSIGN) {
            FileVal value;
            if (!stmt.value || !evalFileExpr(*stmt.value, value, vals, files)) return false;
            if (!fileAssign(stmt, value, vals, files)) return false;
            continue;
        }
        if (stmt.kind == Stmt::CALL) {
            if (!fileCall(stmt, vals, files)) return false;
            continue;
        }
        if (stmt.kind == Stmt::FOR) {
            FileVal lo;
            FileVal hi;
            if (!stmt.b || !stmt.c || !evalFileExpr(*stmt.b, lo, vals, files)
                || !evalFileExpr(*stmt.c, hi, vals, files)) {
                unsupportedError(stmt.flp, "loop in a subprogram that reads a file");
                return false;
            }
            for (int64_t k = lo.i; stmt.rangeAscending ? k <= hi.i : k >= hi.i;
                 stmt.rangeAscending ? ++k : --k) {
                FileVal& loopVar = vals[stmt.loopVar];
                loopVar = FileVal{};
                loopVar.i = k;
                bool bodyReturned = false;
                bool bodyExited = false;
                if (!evalFileStmts(stmt.body, result, bodyReturned, bodyExited, vals, files)) {
                    return false;
                }
                if (bodyReturned) {
                    returned = true;
                    return true;
                }
                if (bodyExited) break;
            }
            continue;
        }
        if (stmt.kind == Stmt::EXIT) {
            FileVal cond;
            cond.i = 1;
            if (stmt.value && !evalFileExpr(*stmt.value, cond, vals, files)) return false;
            if (cond.i) {
                exited = true;
                return true;
            }
            continue;
        }
        if (stmt.kind == Stmt::REPORT || stmt.kind == Stmt::ASSERT) continue;
        unsupportedError(stmt.flp, "statement in a subprogram that reads a file");
        return false;
    }
    return true;
}

AstNodeExpr* Lowering::evalFileInit(const SubprogramDecl& subp, const Expr& call,
                                    const ScopeSave& base) {
    FileVals vals;
    FileReaders files;
    // Bind the formals: a string one takes the actual's text, the rest its value
    for (size_t i = 0; i < subp.formals.size() && i < call.args.size(); ++i) {
        const FormalDecl& formal = subp.formals[i];
        FileVal value;
        bool known = true;
        if (formal.type.mark == "string") {
            if (call.args[i]->kind == Expr::STRING_LIT) {
                value.text = call.args[i]->spelling;
            } else if (call.args[i]->kind == Expr::NAME) {
                stringConstText(call.args[i]->text, value.text);
                known = !value.text.empty();
            } else {
                known = false;
            }
        } else {
            known = evalFileExpr(*call.args[i], value, vals, files);
        }
        if (!known) {
            unsupportedError(call.args[i]->flp, "argument of a subprogram that reads a file");
            return nullptr;
        }
        for (const auto& name : formal.names) vals[name.first] = value;
    }
    const ScopeGuard guard{*this};
    restoreScope(base);
    // The locals, so a read knows how wide the value it fills is
    for (const Decl& decl : subp.decls) {
        if (decl.kind == Decl::FILE) {
            std::string name;
            if (decl.init && decl.init->kind == Expr::STRING_LIT) {
                name = decl.init->spelling;
            } else if (decl.init && decl.init->kind == Expr::NAME) {
                const auto bound = vals.find(decl.init->text);
                if (bound != vals.end()) name = bound->second.text;
                if (name.empty()) stringConstText(decl.init->text, name);
            }
            if (name.empty()) {
                unsupportedError(decl.flp, "file name that is not a string constant");
                return nullptr;
            }
            if (!decl.fileMode.empty() && decl.fileMode != "read"
                && decl.fileMode != "read_mode") {
                unsupportedError(decl.flp, "file opened for writing");
                return nullptr;
            }
            for (const auto& one : decl.names) {
                FileReader reader;
                reader.in.open(name);
                if (!reader.in.is_open()) {
                    unsupportedError(decl.flp, "cannot open file '" + name + "'");
                    return nullptr;
                }
                files.emplace(one.first, std::move(reader));
            }
            continue;
        }
        VType declType;
        if (!resolveType(decl.type, declType)) return nullptr;
        for (const auto& one : decl.names) {
            FileVal& slot = vals[one.first];
            slot.width = declType.width;
            if (slot.bits.empty())
                slot.bits = std::string(static_cast<size_t>(declType.width), '0');
        }
    }
    VType retType;
    if (!resolveType(subp.returnType, retType)) return nullptr;
    FileVal result;
    bool returned = false;
    bool exited = false;
    if (!evalFileStmts(subp.body, result, returned, exited, vals, files)) return nullptr;
    if (!returned) {
        unsupportedError(call.flp, "subprogram that reads a file returns no image");
        return nullptr;
    }
    if (!result.elems.empty()) {
        // An array of elements: indexOffset says where each one sits, counted in
        // elements from the least significant
        if (!retType.isVector() || retType.elemWidth <= 0) {
            unsupportedError(call.flp, "image that is not an array of vectors");
            return nullptr;
        }
        std::string bits(static_cast<size_t>(retType.width), '0');
        for (const auto& elem : result.elems) {
            const int offset = retType.indexOffset(VBound{static_cast<int64_t>(elem.first)});
            if (offset < 0 || offset >= retType.length()) {
                unsupportedError(call.flp, "image element outside the array bounds");
                return nullptr;
            }
            const size_t begin = bits.size() - static_cast<size_t>(offset + 1) * retType.elemWidth;
            const size_t count
                = std::min(elem.second.size(), static_cast<size_t>(retType.elemWidth));
            std::copy(elem.second.end() - static_cast<std::ptrdiff_t>(count), elem.second.end(),
                      bits.begin()
                          + static_cast<std::ptrdiff_t>(begin + retType.elemWidth - count));
        }
        result.bits = std::move(bits);
    }
    if (static_cast<int>(result.bits.size()) < retType.width) {
        result.bits.insert(result.bits.begin(), retType.width - result.bits.size(), '0');
    }
    return makeBitsConst(call.flp, retType.dtp, result.bits);
}

//! Keep the type of the value a call returned
void Lowering::noteCallType(const Expr& call, AstNodeExpr* resultp, const VType& type) {
    m_exprTypes[call.serial] = LoweredType{resultp, type};
    // The data type is shared by every value of this width, so only a type with element
    // structure to keep is worth recording against it, and not where its bounds are
    if (type.kind != VType::ARRAY) return;
    VType& shared = m_arrayDtypes[resultp->dtypep()];
    shared = type;
    if (!type.hasStaticBounds()) {
        shared.setLength(type.length(), type.ascending, !type.hasDirection());
    }
}

//! Whether a statement writes to a line or prints one
bool Lowering::isLineOutput(const Stmt& stmt) const {
    if (stmt.kind != Stmt::CALL) return false;
    const Expr& call = *stmt.value;
    const std::string& name = call.kind == Expr::INDEX && call.a ? call.a->text : call.text;
    return (name == "write" || name == "writeline") && !m_subprograms.count(name);
}

//! Assign valuep to a new variable ahead of the statement being lowered, and read that
//! variable instead: a value a function body reads more than once is not copied per read
AstNodeExpr* Lowering::holdInTemp(FileLine* flp, const std::string& name, AstNodeExpr* valuep) {
    AstVar* const varp
        = new AstVar{flp, VVarType::VAR, "__Vfn_" + std::to_string(++m_localVarSeq) + "__" + name,
                     valuep->dtypep()};
    m_modp->addStmtsp(varp);
    addPendingStmt(newVariableAssign(flp, new AstVarRef{flp, varp, VAccess::WRITE}, valuep));
    return new AstVarRef{flp, varp, VAccess::READ};
}

static std::string tooManyIterations() {
    return "function that runs more than " + std::to_string(MAX_EVAL_ITERATIONS)
           + " iterations of loops for constant actuals";
}

//! Lower a call of a function. A static one, of a function that only depends on its actuals, which
//! are constants or variables with a known value, is evaluated. Any other one runs as statements
//! before the statement around it, and so does one that cannot be evaluated or prints something.
AstNodeExpr* Lowering::lowerFunctionCall(const Expr& call, const VType* contextp,
                                         const SubprogramRef* forcedp) {
    const SubprogramRef* refp = forcedp;
    if (!refp && !resolveCall(call, true, &refp, contextp)) return nullptr;  // Reported why
    const SubprogramDecl& subp = *refp->declp;
    if (comparing()) m_comparedCalls[call.serial] = &subp;
    checkReturns(*refp);
    InlineEnv env;
    // The captured environment supplies enclosing names; formals bind on top of them
    ScopeSave base;
    captureBaseFor(*refp, base, env);
    // A subprogram that reads a file builds its result at elaboration
    if (readsFile(subp)) {
        deleteInlineEnv(env);
        return evalFileInit(subp, call, base);
    }
    const bool canRun = m_materializeLocals;
    Copies copies;
    EvalBacks backs;
    AstNodeStmt* const outerPendingp = takePendingStmts();
    const bool bound = bindSubprogramFormals(call, subp, base, env, canRun ? &copies : nullptr,
                                             canRun ? nullptr : &backs);
    AstNodeStmt* const prologsp = takePendingStmts();
    m_pendingStmtp = outerPendingp;
    if (!bound) {
        deleteInlineEnv(env);
        dropCopies(copies);
        if (prologsp) prologsp->deleteTree();
        return nullptr;
    }
    if (!canRun) {
        AstNodeExpr* const valuep = evaluate(call, *refp, env, base);
        if (valuep) noteCall(call, *refp);
        return valuep;
    }
    const auto isKnown = [&](const FormalDecl& formal) {
        return std::all_of(formal.names.begin(), formal.names.end(),
                           [&](const auto& name) { return knowsValue(env.at(name.first).exprp); });
    };
    if (std::all_of(subp.formals.begin(), subp.formals.end(), isKnown)
        && behaviourOf(*refp) != SubprogramDecl::VARIES) {
        InlineEnv evalEnv = cloneInlineEnv(env);
        for (const FormalDecl& formal : subp.formals) {
            for (const auto& name : formal.names) {
                InlineBinding& binding = evalEnv.at(name.first);
                binding.exprp = useKnownValues(binding.exprp);
            }
        }
        AstNodeExpr* valuep = nullptr;
        {
            const Trying trying{*this};
            valuep = evaluate(call, *refp, evalEnv, base);
            if (valuep && trying.failed()) VL_DO_CLEAR(valuep->deleteTree(), valuep = nullptr);
        }
        const bool endless = !valuep && m_evalIterations > MAX_EVAL_ITERATIONS;
        if (endless) unsupportedError(call.flp, tooManyIterations());
        if (valuep || endless) {
            deleteInlineEnv(env);
            m_pendingStmtp = AstNode::addNextNull(m_pendingStmtp, prologsp);
            if (valuep) noteSilent(call);
            return valuep;
        }
        m_exprTypes.erase(call.serial);
    }
    FnExpansion fn;
    AstNodeStmt* const stmtsp = runBody(call, subp, env, base, prologsp, copies, &fn);
    if (stmtsp) addPendingStmt(stmtsp);
    noteCall(call, *refp);
    return fn.valuep;
}

//######################################################################
// Evaluation of a call during elaboration. The variables have constants as values, and every
// condition is one, so each statement that runs is lowered on its own and the next one follows.
// Whatever this cannot do is an error, which the caller hides if the call can run as statements.

//! The value of a call whose formals are bound to constants in `env`, which is deleted here. Null
//! after an error.
AstNodeExpr* Lowering::evaluate(const Expr& call, const SubprogramRef& ref, InlineEnv& env,
                                const ScopeSave& base) {
    const SubprogramDecl& subp = *ref.declp;
    VL_RESTORER(m_evaluating);
    if (!m_evaluating) {
        m_evalIterations = 0;
        m_evalResults.clear();
    }
    m_evaluating = true;
    const auto finish = [&](AstConst* resultp, const VType& type) {
        if ((type.isVector() && type.elemWidth > 0) || type.kind == VType::RECORD) {
            noteCallType(call, resultp, type);
        }
        return resultp;
    };
    // An expression may be evaluated for its value first and lowered after that, at each level of
    // a recursion. A nested function may also see what its parent has.
    std::string key;
    if (!subp.impure && ref.frame < 0) {
        // The instances of a generic package share their declarations
        key = cvtToHex(&subp) + cvtToHex(ref.scopep) + ref.unit + (m_evalReports ? "/r" : "/");
        for (const auto& entry : env) {
            const AstConst* const constp = VN_CAST(entry.second.nodep(), Const);
            if (!constp) {
                key.clear();
                break;
            }
            const V3Number& num = constp->num();
            key += "," + entry.second.type.typeName + entry.second.type.shapeText() + "="
                   + (num.isDouble() ? exactText(num.toDouble()) : num.ascii());
        }
    }
    if (!key.empty()) {
        const auto it = m_evalResults.find(key);
        if (it != m_evalResults.end() && (it->second.first || Speculation::active())) {
            deleteInlineEnv(env);
            if (it->second.first) {
                return finish(it->second.first->valuep->cloneTree(false), it->second.second);
            }
            unsupportedError(call.flp, "call that cannot be evaluated");
            return nullptr;
        }
        m_evalResults[key];  // Until it succeeds
    }
    const std::size_t lengthErrors = m_designp->lengthErrors.size();
    VL_RESTORER(m_order);
    m_order = Order::UNKNOWN;
    VL_RESTORER(m_callCheckp);
    m_callCheckp = nullptr;
    VL_RESTORER(m_materializeLocals);
    m_materializeLocals = false;
    // Those of the expression around the call stay
    AstNodeStmt* const outerPendingp = takePendingStmts();
    EvalEnd end = EvalEnd::ERROR;
    {
        const BodyScope body{*this, call.flp, subp, env, base};
        m_retFrames.emplace_back();
        ReturnFrame& frame = m_retFrames.back();
        frame.function = true;
        frame.sized = sizedReturn(subp, frame.type);
        AstNodeStmt* initsp = nullptr;
        if (body.entered() && declareLocals(subp, env, true, initsp)) {
            end = evalStmts(subp.body, 0);
        }
        m_retFrames.pop_back();
    }
    discardPendingStmts();
    m_pendingStmtp = outerPendingp;
    if (end == EvalEnd::ERROR) return nullptr;
    if (end != EvalEnd::RETURN) {
        unsupportedError(subp.flp, "function does not return a value on all paths");
        return nullptr;
    }
    AstConst* const resultp = m_evalResultp;
    m_evalResultp = nullptr;
    const VType type = m_evalResultType;
    if (!key.empty() && m_designp->lengthErrors.size() == lengthErrors) {
        m_evalResults[key]
            = std::make_pair(std::make_shared<EvalVar>(resultp->cloneTree(false)), type);
    }
    return finish(resultp, type);
}

//! The constant that an expression is, which this takes
AstConst* Lowering::evalConst(FileLine* flp, AstNodeExpr* valuep) {
    if (!valuep) return nullptr;
    if (AstConst* const constp = VN_CAST(valuep, Const)) return constp;
    AstConst* const constp = foldStatic(valuep);
    valuep->deleteTree();
    if (!constp) unsupportedError(flp, "value that is not static, where elaboration needs it");
    return constp;
}

//! Value of a condition
bool Lowering::evalTest(const Expr& cond, bool& value) {
    const CallCheck check{*this, {&cond}};
    AstConst* const constp = evalConst(cond.flp, lowerCond(cond));
    if (!constp) return false;
    check.finish();
    value = constp->num().isTrue();
    constp->deleteTree();
    return true;
}

//! Give a formal the value of its actual, which `binding` has. One of mode out or inout is a
//! variable, and `backs` takes `place`, where its last value goes.
bool Lowering::evalFormal(const Expr& actual, InlineBinding& binding, PortMode mode,
                          EvalPlace&& place, EvalBacks& backs) {
    AstConst* const constp = evalConst(actual.flp, binding.exprp);
    binding.exprp = constp;
    binding.lvalue = false;
    if (!constp) return false;
    if (mode == PortMode::IN) return true;
    binding.exprp = nullptr;
    binding.evalp = std::make_shared<EvalVar>(constp);
    // As copyActual does
    if (mode == PortMode::OUT && !binding.type.isVector() && binding.type.kind != VType::RECORD) {
        AstConst* const startp
            = evalConst(actual.flp, resizeExpr(makeDefaultValue(actual.flp, binding.type),
                                               binding.type, actual.flp));
        if (!startp) return false;
        binding.evalp = std::make_shared<EvalVar>(startp);
    }
    backs.emplace_back(binding.evalp, std::move(place));
    return true;
}

//! The alias of an object that a name denotes in a body, or null
const AliasInfo* Lowering::localAlias(const Expr& name) const {
    if (name.kind != Expr::NAME || activeEnv().count(name.text)) return nullptr;
    const auto it = m_aliases.find(name.text);
    return it == m_aliases.end() ? nullptr : &it->second;
}

//! The name of the object that a name is a part of, which is null if it is not one, and the
//! variable of an evaluated body that this is
const Expr* Lowering::evalBase(const Expr& name, EvalPlace& place) const {
    const Expr* basep = &name;
    while (basep->kind != Expr::NAME || localAlias(*basep)) {
        if (const AliasInfo* const aliasp = localAlias(*basep)) {
            basep = aliasp->designatorp;
        } else if ((basep->kind == Expr::INDEX || basep->kind == Expr::SLICE
                    || basep->kind == Expr::SELECTED)
                   && basep->a) {
            basep = basep->a.get();
        } else {
            return nullptr;
        }
    }
    const auto it = activeEnv().find(basep->text);
    if (it != activeEnv().end()) place.evalp = it->second.evalp;
    return basep;
}

//! Find where in the variable of `place` the value `readp` of a name is. The calls in its indices
//! may have changed the variable after it was read, so `readp` gets what it holds now.
bool Lowering::findPlace(const Expr& name, AstNodeExpr*& readp, EvalPlace& place) {
    if (!place.evalp) return true;
    place.width = isNullDType(readp->dtypep()) ? 0 : readp->width();
    if (!place.width) return true;
    AstBitsToRealD* const realp = VN_CAST(readp, BitsToRealD);
    place.real = realp;
    AstNodeExpr* nodep = realp ? realp->lhsp() : readp;
    bool known = true;
    while (AstSel* const selp = VN_CAST(nodep, Sel)) {
        AstConst* const lsbp = foldStatic(selp->lsbp());
        known &= lsbp != nullptr;
        if (lsbp) place.lsb += lsbp->toSInt();
        if (lsbp) lsbp->deleteTree();
        nodep = selp->fromp();
    }
    // The width tells that no part was folded, which would not tell its place
    const int whole = place.evalp->valuep->width();
    known = known && VN_IS(nodep, Const) && nodep->width() == whole && place.lsb >= 0
            && place.lsb + place.width <= whole;
    if (!known) {
        unsupportedError(name.flp, "part of a variable that elaboration cannot find");
        return false;
    }
    if (nodep == readp) return true;  // It has no index
    AstConst* const valuep = place.evalp->valuep->cloneTree(false);
    valuep->dtypep(nodep->dtypep());
    nodep->replaceWith(valuep);
    nodep->deleteTree();
    return true;
}

//! The variable, or a part of one, that the target of an assignment names now. Returns its value,
//! or null after an error.
AstNodeExpr* Lowering::evalPlace(const Expr& target, EvalPlace& place) {
    const Expr* const basep = evalBase(target, place);
    if (!basep) {
        unsupportedError(target.flp, "assignment target form, where elaboration needs the value");
        return nullptr;
    }
    // What is only tried must not change a variable that is used after it
    if (!place.evalp || place.evalp->speculation != Speculation::innermost()) {
        unsupportedError(target.flp, "assignment to '" + basep->spelling
                                         + "', where elaboration needs the value of the call");
        return nullptr;
    }
    AstNodeExpr* readp = lowerDesignator(target, false);
    if (!readp) return nullptr;
    place.type = typeOfTarget(target, readp);
    if (findPlace(target, readp, place)) return readp;
    readp->deleteTree();
    return nullptr;
}

//! Give a variable or a part of one a value, which this takes
void Lowering::evalStore(const EvalPlace& place, AstConst* valuep) {
    if (m_typeProbep) m_typeProbep->noteChange(place.evalp);
    AstConst*& varp = place.evalp->valuep;
    if (place.width == varp->width()) {
        valuep->dtypep(varp->dtypep());
        std::swap(varp, valuep);
    } else {
        for (int bit = 0; bit < place.width; ++bit) {
            const V3Number& from = valuep->num();
            varp->num().setBit(place.lsb + bit, from.bitIs1(bit)   ? '1'
                                                : from.bitIsX(bit) ? 'x'
                                                : from.bitIsZ(bit) ? 'z'
                                                                   : '0');
        }
    }
    valuep->deleteTree();
    m_actualTypes.clear();  // The width of a slice may depend on it
}

bool Lowering::evalAssign(const Stmt& stmt) {
    const CallCheck check{*this, expressionsOf(stmt)};
    FileLine* const flp = stmt.flp;
    EvalPlace place;
    AstNodeExpr* const readp = evalPlace(*stmt.target, place);
    if (!readp) return false;
    readp->deleteTree();
    // The target constrains the value, e.g. an aggregate's width
    const VType* const typep = place.type.dtp ? &place.type : nullptr;
    AstNodeExpr* valuep = typep && place.type.width > 0
                              ? lowerValue(*stmt.value, place.type, "assignment value")
                              : lowerExpr(*stmt.value, typep);
    if (valuep && place.real) valuep = new AstRealToBits{flp, valuep};
    AstConst* const constp = evalConst(flp, valuep);
    if (!constp) return false;
    if (place.width && constp->width() != place.width) {
        unsupportedError(flp, "assignment of a value of another width");
        constp->deleteTree();
        return false;
    }
    evalStore(place, constp);
    check.finish();
    return true;
}

bool Lowering::evalProcedure(const Stmt& stmt, int depth) {
    if (isLineOutput(stmt)) return evalReport(stmt);
    const CallCheck check{*this, expressionsOf(stmt)};
    const Expr& call = *stmt.value;
    const SubprogramRef* refp = nullptr;
    const SubprogramDecl* const subp = resolveCall(call, false, &refp);
    if (!subp) {
        unsupportedError(stmt.flp, "call of this procedure, where elaboration needs the value");
        return false;
    }
    InlineEnv env;
    ScopeSave base;
    captureBaseFor(*refp, base, env);
    EvalBacks backs;
    if (!bindSubprogramFormals(call, *subp, base, env, nullptr, &backs)) {
        deleteInlineEnv(env);
        return false;
    }
    EvalEnd end = EvalEnd::ERROR;
    {
        VL_RESTORER(m_callCheckp);
        m_callCheckp = nullptr;
        const BodyScope body{*this, call.flp, *subp, env, base};
        m_retFrames.emplace_back();
        AstNodeStmt* initsp = nullptr;
        if (body.entered() && declareLocals(*subp, env, true, initsp)) {
            end = evalStmts(subp->body, depth);
        }
        m_retFrames.pop_back();
    }
    if (end == EvalEnd::ERROR) return false;
    for (const auto& back : backs) evalStore(back.second, back.first->valuep->cloneTree(false));
    check.finish();
    return true;
}

//! A report, an assert or text for a line, which only a call that runs has a place for. Without
//! one, only what the calls in it do matters.
bool Lowering::evalReport(const Stmt& stmt) {
    const bool assertion = stmt.kind == Stmt::ASSERT;
    std::vector<const Expr*> parts{stmt.severityExpr.get()};
    if (stmt.kind == Stmt::CALL) {
        for (const ExprP& argp : stmt.value->args) parts.push_back(argp.get());
    } else {
        parts.push_back(assertion ? stmt.message.get() : stmt.value.get());
    }
    const auto unseen = [&](const Expr* partp) { return !partp || !hasToRun(*partp); };
    parts.erase(std::remove_if(parts.begin(), parts.end(), unseen), parts.end());
    if (assertion && (m_evalReports || !parts.empty() || hasToRun(*stmt.value))) {
        bool holds = false;
        if (!evalTest(*stmt.value, holds)) return false;
        if (holds) return true;
    } else if (assertion) {
        return true;
    }
    if (m_evalReports) {
        unsupportedError(stmt.flp, "report, where elaboration needs the value");
        return false;
    }
    const CallCheck check{*this, parts};
    const VType severity = severityType(stmt.flp);
    const VType message = openStringType(stmt.flp);
    const auto typeOfPart = [&](const Expr* partp) -> const VType* {
        if (partp == stmt.severityExpr.get()) return &severity;
        return stmt.kind == Stmt::CALL ? nullptr : &message;
    };
    if (!std::all_of(parts.begin(), parts.end(),
                     [&](const Expr* partp) { return lowerUnseen(*partp, typeOfPart(partp)); })) {
        return false;
    }
    check.finish();
    return true;
}

//! Run the calls in an expression whose value nobody uses, but whose place gives this type. False
//! after an error.
bool Lowering::lowerUnseen(const Expr& expr, const VType* contextp) {
    if (!hasToRun(expr)) return true;
    AstNodeExpr* valuep = lowerExpr(expr, contextp);
    if (m_evaluating) valuep = evalConst(expr.flp, valuep);
    if (valuep) valuep->deleteTree();
    return valuep;
}

//! Run the calls in two bounds whose values are known without that. The index type is an integer
//! if it is null. False after an error.
bool Lowering::lowerUnseenBounds(const Expr& left, const Expr& right, const VType* indexp) {
    const VType index = indexp ? *indexp : intType(left.flp);
    return lowerUnseen(left, &index) && lowerUnseen(right, &index);
}

Lowering::EvalEnd Lowering::evalReturn(const Stmt& stmt) {
    if (!m_retFrames.back().function) return EvalEnd::RETURN;
    const CallCheck check{*this, expressionsOf(stmt)};
    VType type;
    AstNodeExpr* const valuep = returnValue(stmt, type);
    AstConst* const constp
        = evalConst(stmt.flp, valuep ? resizeExpr(valuep, type, stmt.flp) : nullptr);
    if (!constp) return EvalEnd::ERROR;
    check.finish();
    m_evalResultp = constp;
    m_evalResultType = type;
    return EvalEnd::RETURN;
}

Lowering::EvalEnd Lowering::evalCase(const Stmt& stmt, int depth) {
    AstNodeExpr* selectorp = nullptr;
    {
        const CallCheck check{*this, {stmt.selector.get()}};
        selectorp = lowerExpr(*stmt.selector, nullptr);
        if (!selectorp) return EvalEnd::ERROR;
        check.finish();
    }
    const VType selType = selectorType(*stmt.selector, selectorp->dtypep());
    AstConst* const constp = evalConst(stmt.flp, selectorp->cloneTree(false));
    bool ok = constp && !constp->num().isFourState();
    ChoiceCover covered;
    ok = ok && classifyArms(stmt.caseItems, selectorp, selType, covered);
    // Every choice is lowered, so that a bad one is found
    const std::vector<StmtP>* armp = nullptr;
    for (const auto& item : stmt.caseItems) {
        if (!ok) break;
        if (deadArm(item.first)) continue;
        std::vector<AstConst*> cops;
        WideRanges wide;
        ok = lowerChoiceConsts(item.first, selectorp, selType, cops, &wide);
        bool matches = (cops.empty() && wide.empty()) || (ok && wideContains(wide, constp));
        for (AstConst* const cop : cops) {
            matches |= cop->num().isCaseEq(constp->num());
            cop->deleteTree();
        }
        if (ok && matches && !armp) armp = &item.second;
    }
    if (constp) constp->deleteTree();
    selectorp->deleteTree();
    if (ok && !armp) errorCaseCoverage(stmt.flp);
    return ok && armp ? evalStmts(*armp, depth) : EvalEnd::ERROR;
}

Lowering::EvalEnd Lowering::evalLoop(const Stmt& stmt, int depth) {
    FileLine* const flp = stmt.flp;
    const bool isFor = stmt.kind == Stmt::FOR;
    VType range;
    if (isFor && !loopRange(stmt, range)) return EvalEnd::ERROR;
    if (isFor && !range.hasStaticBounds()) {
        unsupportedError(flp, "loop range that is not static, where elaboration needs the value");
        return EvalEnd::ERROR;
    }
    VType enumType;
    const VType* const enump = isFor && loopEnumType(stmt, enumType) ? &enumType : nullptr;
    // The parameter hides a name of the same spelling only inside the loop (IEEE 1076-2008
    // 10.10)
    InlineEnv& env = activeEnv();
    InlineBinding hidden;
    if (isFor) std::swap(hidden, env[stmt.loopVar]);
    EvalEnd end = EvalEnd::NORMAL;
    for (int64_t position = 0; !isFor || position < range.rangeLength(); ++position) {
        bool holds = true;
        if (isFor) {
            m_actualTypes.clear();
            bindName(env, stmt.loopVar,
                     InlineBinding{loopValue(flp, range.indexAt(position), enump), false, true,
                                   enump ? *enump : intType(flp), nullptr});
        } else if (stmt.value && !evalTest(*stmt.value, holds)) {
            end = EvalEnd::ERROR;
        }
        if (!holds || end == EvalEnd::ERROR) break;
        // The cap is on all iterations under one call, so nested loops stay bounded too
        if (++m_evalIterations > MAX_EVAL_ITERATIONS) {
            unsupportedError(flp, tooManyIterations());
            end = EvalEnd::ERROR;
            break;
        }
        end = evalStmts(stmt.body, depth);
        const bool own = m_evalLabel.empty() || m_evalLabel == stmt.loopLabel;
        if (end == EvalEnd::NEXT && own) end = EvalEnd::NORMAL;
        if (end == EvalEnd::NORMAL) continue;
        if (end == EvalEnd::EXIT && own) end = EvalEnd::NORMAL;
        break;
    }
    if (isFor) {
        std::swap(hidden, env[stmt.loopVar]);
        if (hidden.exprp) hidden.exprp->deleteTree();
        if (!env[stmt.loopVar].nodep()) env.erase(stmt.loopVar);
    }
    return end;
}

Lowering::EvalEnd Lowering::evalStmts(const std::vector<StmtP>& stmts, int depth) {
    if (depth > 64) {
        unsupportedError(m_inlineFrames.back().declp->flp, "statement nesting is too deep");
        return EvalEnd::ERROR;
    }
    for (const StmtP& stmtp : stmts) {
        const Stmt& stmt = *stmtp;
        EvalEnd end = EvalEnd::NORMAL;
        bool holds = true;
        switch (stmt.kind) {
        case Stmt::VAR_ASSIGN:
            if (!evalAssign(stmt)) end = EvalEnd::ERROR;
            break;
        case Stmt::REPORT:
        case Stmt::ASSERT:
            if (!evalReport(stmt)) end = EvalEnd::ERROR;
            break;
        case Stmt::CALL:
            if (!evalProcedure(stmt, depth + 1)) end = EvalEnd::ERROR;
            break;
        case Stmt::RETURN: end = evalReturn(stmt); break;
        case Stmt::IF: {
            VL_RESTORER_CLEAR(m_shared);
            if (!shareSelector(stmt)) return EvalEnd::ERROR;
            for (const auto& branch : stmt.branches) {
                if (branch.first && !evalTest(*branch.first, holds)) return EvalEnd::ERROR;
                if (branch.first && !holds) continue;
                end = evalStmts(branch.second, depth + 1);
                break;
            }
            break;
        }
        case Stmt::CASE: end = evalCase(stmt, depth + 1); break;
        case Stmt::FOR:
        case Stmt::WHILE:
        case Stmt::LOOP: end = evalLoop(stmt, depth + 1); break;
        case Stmt::EXIT:
        case Stmt::NEXT:
            if (stmt.value && !evalTest(*stmt.value, holds)) return EvalEnd::ERROR;
            if (!holds) break;
            m_evalLabel = stmt.loopLabel;
            end = stmt.kind == Stmt::EXIT ? EvalEnd::EXIT : EvalEnd::NEXT;
            break;
        default:
            unsupportedError(stmt.flp, "this statement form, where elaboration needs the value");
            end = EvalEnd::ERROR;
        }
        if (end != EvalEnd::NORMAL) return end;
    }
    return EvalEnd::NORMAL;
}

AstNodeStmt* Lowering::lowerUniform(const Expr& callExpr) {
    FileLine* const flp = callExpr.flp;
    if (callExpr.args.size() != 3) {
        unsupportedError(flp, "'uniform' without three arguments");
        return nullptr;
    }
    AstNodeDType* const intDtp = intType(flp).dtp;
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    AstNodeDType* const realDtp = findBasic(flp, VBasicDTypeKwd::DOUBLE);
    const auto typed = [&](AstNodeExpr* nodep, AstNodeDType* dtp) {
        nodep->dtypep(dtp);
        return nodep;
    };
    const auto intConst = [&](int64_t value) { return makeIntConst(flp, value); };
    // The seed after its step, s' = a*(s rem m) - (s/m)*b, plus c when that is negative. The
    // seed is lowered once and copied per use, so each use is the same value.
    const auto seedStep
        = [&](const Expr& seedExpr, int64_t m, int64_t a, int64_t b, int64_t c) -> AstNodeExpr* {
        AstNodeExpr* const seedp = lowerExpr(seedExpr, nullptr);
        if (!seedp) return nullptr;
        const auto stepValue = [&]() -> AstNodeExpr* {
            AstNodeExpr* const remp
                = typed(new AstModDivS{flp, seedp->cloneTree(false), intConst(m)}, intDtp);
            AstNodeExpr* const quotp
                = typed(new AstDivS{flp, seedp->cloneTree(false), intConst(m)}, intDtp);
            AstNodeExpr* const scaledp = typed(new AstMul{flp, intConst(a), remp}, intDtp);
            AstNodeExpr* const offsetp = typed(new AstMul{flp, quotp, intConst(b)}, intDtp);
            return typed(new AstSub{flp, scaledp, offsetp}, intDtp);
        };
        AstNodeExpr* const resultp = typed(
            new AstCond{flp, typed(new AstLtS{flp, stepValue(), intConst(0)}, bitDtp),
                        typed(new AstAdd{flp, stepValue(), intConst(c)}, intDtp), stepValue()},
            intDtp);
        seedp->deleteTree();
        return resultp;
    };
    // Both seeds step before the result, which reads the new seeds, as the reference body does
    AstNodeExpr* const seed1p = seedStep(*callExpr.args[0], 53668, 40014, 12211, 2147483563);
    AstNodeExpr* const seed2p = seedStep(*callExpr.args[1], 52774, 40692, 3791, 2147483399);
    AstNodeExpr* const write1p = seed1p ? lowerDesignator(*callExpr.args[0], true) : nullptr;
    AstNodeExpr* const write2p = seed2p ? lowerDesignator(*callExpr.args[1], true) : nullptr;
    AstNodeExpr* const z1p = lowerExpr(*callExpr.args[0], nullptr);
    AstNodeExpr* const z2p = lowerExpr(*callExpr.args[1], nullptr);
    AstNodeExpr* const writeXp = lowerDesignator(*callExpr.args[2], true);
    if (!seed1p || !seed2p || !write1p || !write2p || !z1p || !z2p || !writeXp) {
        for (AstNodeExpr* const nodep : {seed1p, seed2p, write1p, write2p, z1p, z2p, writeXp}) {
            if (nodep) nodep->deleteTree();
        }
        return nullptr;
    }
    // The difference of the seeds, plus 2147483562 when it is below 1; scaled to [0, 1)
    const auto diffValue = [&]() {
        return typed(new AstSub{flp, z1p->cloneTree(false), z2p->cloneTree(false)}, intDtp);
    };
    AstNodeExpr* const zp
        = typed(new AstCond{flp, typed(new AstLtS{flp, diffValue(), intConst(1)}, bitDtp),
                            typed(new AstAdd{flp, diffValue(), intConst(2147483562)}, intDtp),
                            diffValue()},
                intDtp);
    AstNodeExpr* const realZp = typed(new AstIToRD{flp, zp}, realDtp);
    AstNodeExpr* const scaleConstp
        = typed(new AstConst{flp, AstConst::RealDouble{}, 4.656613e-10}, realDtp);
    AstNodeExpr* const scaledp = typed(new AstMulD{flp, realZp, scaleConstp}, realDtp);
    z1p->deleteTree();
    z2p->deleteTree();
    AstNodeStmt* const seed1Stmtp = new AstAssign{flp, write1p, seed1p};
    AstNodeStmt* const seed2Stmtp = new AstAssign{flp, write2p, seed2p};
    AstNodeStmt* const resultStmtp = new AstAssign{flp, writeXp, scaledp};
    return AstNode::addNext<AstNodeStmt, AstNodeStmt>(
        AstNode::addNext<AstNodeStmt, AstNodeStmt>(seed1Stmtp, seed2Stmtp), resultStmtp);
}

AstNodeStmt* Lowering::lowerProcedureCall(const Expr& callExpr) {
    // ieee.math_real is not parsed, so its uniform is lowered here
    if (callExpr.kind == Expr::INDEX && callExpr.a && callExpr.a->text == "uniform"
        && !m_subprograms.count("uniform")) {
        return lowerUniform(callExpr);
    }
    const SubprogramRef* refp = nullptr;
    const SubprogramDecl* const subp = resolveCall(callExpr, false, &refp);
    if (!subp) {
        const std::string name
            = callExpr.kind == Expr::INDEX && callExpr.a ? callExpr.a->text : callExpr.text;
        if (!m_subprograms.count(name)) {
            callExpr.flp->v3error("VHDL: unknown subprogram '" + name + "'.");
        }
        return nullptr;  // resolveCall reported the reason for a known subprogram
    }
    compareCall(callExpr, subp);
    VL_RESTORER(m_order);
    m_order = orderOf(callExpr) == Order::FIXED ? Order::FIXED : m_order;
    InlineEnv env;
    // The captured environment supplies enclosing names; formals bind on top of them
    ScopeSave base;
    captureBaseFor(*refp, base, env);
    Copies copies;
    AstNodeStmt* const outerPendingp = takePendingStmts();
    const bool bound = bindSubprogramFormals(callExpr, *subp, base, env, &copies, nullptr);
    AstNodeStmt* const prologsp = takePendingStmts();
    m_pendingStmtp = outerPendingp;
    if (!bound) {
        deleteInlineEnv(env);
        dropCopies(copies);
        if (prologsp) prologsp->deleteTree();
        return nullptr;
    }
    return runBody(callExpr, *subp, env, base, prologsp, copies, nullptr);
}

//! Bind a formal to a variable that stands for the actual in its binding: that gives it the value
//! it starts with, and takes the one it ends with if the mode is not in. `sourcep` is the actual
//! as the source has it.
void Lowering::copyActual(const std::string& name, InlineBinding& binding, PortMode mode,
                          const Expr* sourcep, Copies& copies) {
    AstNodeExpr* valuep = binding.exprp;
    FileLine* const flp = valuep->fileline();
    const bool composite = binding.type.isVector() || binding.type.kind == VType::RECORD;
    const bool back = mode != PortMode::IN;
    valuep->foreach([](AstVarRef* refp) { refp->access(VAccess::READ); });
    const auto define = [&](const std::string& what, AstNodeExpr* startp, const Expr* fromp) {
        AstVar* const varp = newInternalVar(
            flp, "__Vproc_" + std::to_string(++m_procVarSeq) + "__" + what, startp->dtypep());
        m_modp->addStmtsp(varp);
        m_variables.insert(varp);
        FormalCopy copy;
        copy.varp = varp;
        copy.startp = newVariableAssign(flp, new AstVarRef{flp, varp, VAccess::WRITE}, startp);
        copy.name = what;
        addPendingStmt(copy.startp, fromp);
        return copy;
    };
    if (!back) {
        binding.lvalue = false;
        if (AstConst* const constp = foldStatic(valuep)) {
            valuep->deleteTree();
            binding.exprp = constp;
            return;
        }
        if (!composite && binding.type.dtp) valuep = resizeExpr(valuep, binding.type, flp);
        FormalCopy copy = define(name, valuep, sourcep);
        copy.actualp = valuep->cloneTree(false);
        copy.composite = composite;
        binding.exprp = new AstVarRef{flp, copy.varp, VAccess::READ};
        copies.push_back(copy);
        return;
    }
    // The actual is a place, which does not change when the body changes an index in it
    AstNode* nodep = valuep;
    if (AstBitsToRealD* const realp = VN_CAST(nodep, BitsToRealD)) nodep = realp->lhsp();
    while (AstSel* const selp = VN_CAST(nodep, Sel)) {
        nodep = selp->fromp();
        if (VN_IS(selp->lsbp(), Const)) continue;
        AstNodeExpr* const lsbp = selp->lsbp()->unlinkFrBack();
        if (AstConst* const constp = foldStatic(lsbp)) {
            lsbp->deleteTree();
            selp->lsbp(constp);
            continue;
        }
        FormalCopy copy = define(name + "__at", lsbp, nullptr);
        copy.actualp = lsbp->cloneTree(false);
        copy.position = true;
        selp->lsbp(new AstVarRef{flp, copy.varp, VAccess::READ});
        copies.push_back(copy);
    }
    if (!VN_IS(nodep, VarRef)) return;  // An array without elements
    // An out scalar starts at its default value (IEEE 1076-2008 4.2.2.2). An array or record may
    // be passed by reference, and both GHDL and NVC do: the elements the body leaves alone keep
    // the actual's values.
    const bool fresh = mode == PortMode::OUT && !composite;
    AstNodeExpr* const startp
        = fresh ? resizeExpr(makeDefaultValue(flp, binding.type), binding.type, flp)
                : valuep->cloneTree(false);
    startp->dtypep(valuep->dtypep());
    FormalCopy copy = define(name, startp, mode == PortMode::INOUT ? sourcep : nullptr);
    copy.actualp = valuep;
    copy.back = true;
    copy.fresh = fresh;
    copy.composite = composite;
    binding.exprp = new AstVarRef{flp, copy.varp, VAccess::WRITE};
    copies.push_back(copy);
}

void Lowering::dropCopies(Copies& copies) {
    for (const FormalCopy& copy : copies) copy.actualp->deleteTree();
    copies.clear();
}

//! The reference to the object that a place is a part of
static AstVarRef* placeBase(AstNodeExpr* placep) {
    AstBitsToRealD* const realp = VN_CAST(placep, BitsToRealD);
    return VN_CAST((realp ? realp->lhsp() : placep)->baseFromp(true), VarRef);
}

//! Whether statements change an object that is declared outside processes
bool Lowering::changesObjects(const AstNodeStmt* stmtsp) const {
    for (const AstNode* stmtp = stmtsp; stmtp; stmtp = stmtp->nextp()) {
        if (stmtp->exists([&](const AstNode* nodep) {
                const AstVarRef* const refp = VN_CAST(nodep, VarRef);
                return VN_IS(nodep, AssignDly) || VN_IS(nodep, AssignForce)
                       || (refp && refp->access().isWriteOrRW()
                           && m_designp->sharedVariables.count(refp->varp()));
            })) {
            return true;
        }
    }
    return false;
}

//! Run a call as statements, once the actuals are bound: `prologsp` evaluates them, and the body
//! and the copies back follow. A function leaves its result in `fnp`, whose value is null after an
//! error. Without a function, null is a call without an effect.
AstNodeStmt* Lowering::runBody(const Expr& call, const SubprogramDecl& subp, InlineEnv& env,
                               ScopeSave& base, AstNodeStmt* prologsp, Copies& copies,
                               FnExpansion* fnp) {
    AstNodeStmt* stmtsp = nullptr;
    {
        const KnownScope scope{*this};
        stmtsp = expandSubprogram(call, subp, env, base, fnp);
    }
    stmtsp = AstNode::addNextNull(prologsp, stmtsp);
    if (fnp && fnp->valuep && !m_inProcess && m_inlineFrames.empty() && changesObjects(stmtsp)) {
        // This statement may run more often than in VHDL
        unsupportedError(call.flp,
                         "function that changes a signal or a shared variable outside a process");
        VL_DO_CLEAR(fnp->valuep->deleteTree(), fnp->valuep = nullptr);
    }
    if (fnp && !fnp->valuep) {
        if (stmtsp) stmtsp->deleteTree();
        dropCopies(copies);
        return nullptr;
    }
    for (FormalCopy& copy : copies) {
        if (!copy.back) continue;
        FileLine* const flp = copy.varp->fileline();
        AstNodeExpr* const placep = copy.actualp->cloneTree(false);
        placeBase(placep)->access(VAccess::WRITE);
        copy.backp = newVariableAssign(flp, placep, new AstVarRef{flp, copy.varp, VAccess::READ});
        stmtsp = AstNode::addNextNull(stmtsp, copy.backp);
    }
    settleCopies(copies, stmtsp);
    if (fnp) settleResult(call, *fnp, stmtsp);
    return stmtsp;
}

//! Delete a statement of a list that is not in the tree yet
static void dropStmt(AstNodeStmt*& stmtsp, AstNodeStmt* stmtp) {
    if (stmtp == stmtsp) {
        stmtsp
            = stmtp->nextp() ? VN_AS(stmtp->nextp()->unlinkFrBackWithNext(), NodeStmt) : nullptr;
    } else {
        stmtp->unlinkFrBack();
    }
    stmtp->deleteTree();
}

//! Let the body of a call use the actuals themselves where that gives the same as the copies.
//! This looks at the statements that are generated, so it does not matter how the source writes
//! or reads an object. Takes the copies.
void Lowering::settleCopies(Copies& copies, AstNodeStmt*& stmtsp) {
    struct Use final {
        AstVarRef* refp;
        int at;  // Number of the statement of the list it is in
        bool later;  // Writes a signal, whose value changes after a delta
    };
    // The largest first, as another one may have to stay a copy because of it. The positions
    // last, as the places use them.
    std::stable_sort(copies.begin(), copies.end(), [](const FormalCopy& a, const FormalCopy& b) {
        if (a.position != b.position) return b.position;
        return a.varp->width() > b.varp->width();
    });
    for (const FormalCopy& copy : copies) {
        std::unordered_map<const AstVar*, std::vector<Use>> uses;
        std::vector<int> waits;
        int start = -1;
        int end = -1;
        int at = 0;
        for (AstNode* stmtp = stmtsp; stmtp; stmtp = stmtp->nextp(), ++at) {
            if (stmtp == copy.startp) start = at;
            if (stmtp == copy.backp) end = at;
            stmtp->foreach([&](AstNode* nodep) {
                if (nodep->isTimingControl()) waits.push_back(at);
                if (AstVarRef* const refp = VN_CAST(nodep, VarRef)) {
                    uses[refp->varp()].push_back({refp, at, false});
                }
            });
            stmtp->foreach([&](AstAssignDly* assignp) {
                assignp->lhsp()->foreach([&](const AstVarRef* refp) {
                    if (!refp->access().isWriteOrRW()) return;
                    for (Use& use : uses[refp->varp()]) use.later |= use.refp == refp;
                });
            });
        }
        UASSERT_OBJ(start >= 0, copy.varp, "Copy of an actual without a first value");
        const std::vector<Use>& own = uses[copy.varp];
        int last = end;
        int firstWrite = copy.fresh ? start : INT_MAX;
        int reads = 0;
        for (const Use& use : own) {
            if (use.at == start || use.at == end) continue;
            last = std::max(last, use.at);
            if (use.refp->access().isWriteOrRW()) firstWrite = std::min(firstWrite, use.at);
            if (use.refp->access().isReadOrRW()) ++reads;
        }
        // Keep one that costs less than what it stands for, or that the bounds of a type use
        bool keep = !copy.back
                    && (firstWrite != INT_MAX
                        || (reads > 1 && copy.actualp->nodeCount() > MAX_LOCAL_VALUE_NODES));
        for (AstNodeExpr* const originp : m_origins) {
            keep |= originp->exists(
                [&](const AstVarRef* refp) { return refp->varp() == copy.varp; });
        }
        const bool waiting = std::any_of(waits.begin(), waits.end(),
                                         [&](int wait) { return wait > start && wait <= last; });
        // What the last statement assigns, after it has read the copy
        const AstNode* lastp = nullptr;
        at = 0;
        for (AstNode* stmtp = stmtsp; stmtp; stmtp = stmtp->nextp(), ++at) {
            const AstAssign* const assignp = at == last ? VN_CAST(stmtp, Assign) : nullptr;
            if (assignp) lastp = assignp->lhsp()->baseFromp(true);
        }
        const AstVarRef* const basep = copy.back ? placeBase(copy.actualp) : nullptr;
        bool aliased = false;  // The body reaches the actual in another way too
        copy.actualp->foreach([&](AstVarRef* readp) {
            AstVar* const varp = readp->varp();
            if (varp->isParam()) return;
            // Another process may change it during the wait
            keep
                |= waiting && (!m_variables.count(varp) || m_designp->sharedVariables.count(varp));
            int lsb = 0;
            int width = 0;
            if (!selectedBits(readp, lsb, width)) {
                lsb = 0;
                width = varp->width();
            }
            for (const Use& use : uses[varp]) {
                if (use.at <= start || use.at > last || use.at == end) continue;
                int useLsb = 0;
                int useWidth = 0;
                if (selectedBits(use.refp, useLsb, useWidth)
                    && (useLsb >= lsb + width || lsb >= useLsb + useWidth)) {
                    continue;
                }
                if (use.refp->access().isWriteOrRW()) {
                    if (use.later || (readp != basep && use.refp == lastp)) continue;
                    aliased = true;
                } else if (readp == basep && use.at >= firstWrite) {
                    aliased = true;
                }
            }
        });
        if (aliased && copy.composite) {
            auditNote(copy.varp->fileline(),
                      "Array or record parameter '" + copy.name
                          + "' overlaps what the subprogram accesses in another way, so the"
                            " result depends on whether it is copied (IEEE 1076-2008 4.2.2.2)");
        }
        if (keep || aliased) continue;
        for (const Use& use : own) {
            if ((use.at == start && !copy.fresh) || use.at == end) continue;
            AstNodeExpr* const newp = copy.actualp->cloneTree(false);
            if (use.refp->access().isWriteOrRW()) { placeBase(newp)->access(use.refp->access()); }
            use.refp->replaceWith(newp);
            use.refp->deleteTree();
        }
        if (!copy.fresh) dropStmt(stmtsp, copy.startp);
        if (copy.backp) dropStmt(stmtsp, copy.backp);
    }
    dropCopies(copies);
}

//! Let the value of a call be the one that its last statement assigns to the result, if that is
//! the only one and gives the same: nothing later in the expression changes what it reads
void Lowering::settleResult(const Expr& call, FnExpansion& fn, AstNodeStmt*& stmtsp) {
    const AstVar* const varp = VN_AS(fn.valuep, VarRef)->varp();
    AstNode* lastp = stmtsp;
    while (lastp->nextp()) lastp = lastp->nextp();
    AstAssign* const assignp = VN_CAST(lastp, Assign);
    const AstVarRef* const refp = assignp ? VN_CAST(assignp->lhsp(), VarRef) : nullptr;
    if (!refp || refp->varp() != varp) return;
    for (const AstNode* stmtp = stmtsp; stmtp; stmtp = stmtp->nextp()) {
        if (stmtp->exists(
                [&](const AstVarRef* usep) { return usep != refp && usep->varp() == varp; })) {
            return;
        }
    }
    AstNodeExpr* const valuep = assignp->rhsp();
    if (!VN_IS(valuep, Const)
        && (m_order == Order::FIXED
            || (assignp != stmtsp && !VN_IS(valuep, VarRef)
                && valuep->nodeCount() > MAX_LOCAL_VALUE_NODES))) {
        return;
    }
    valuep->unlinkFrBack();
    dropStmt(stmtsp, assignp);
    fn.valuep->deleteTree();
    fn.valuep = valuep;
    if (fn.type.dtp) noteCallType(call, valuep, fn.type);
}

Lowering::BodyScope::BodyScope(Lowering& lowering, FileLine* flp, const SubprogramDecl& subp,
                               InlineEnv& env, const ScopeSave& base)
    : m_lowering{lowering}
    , m_subp{subp}
    , m_env{env}
    , m_outerEnvp{lowering.m_inlinep}
    , m_outer{lowering.saveScope()} {
    // An actual may call this same subprogram again: nesting is not recursion. The end of a
    // recursion has to be static, as each call is expanded.
    if (lowering.m_inlineFrames.empty()) lowering.m_recursiveCalls = 0;
    int& depth = lowering.m_functionDepth[&subp];
    if (depth >= MAX_RECURSION_DEPTH
        || (depth > 0 && ++lowering.m_recursiveCalls > MAX_FOLD_ITERATIONS)) {
        unsupportedError(flp,
                         std::string{"recursive call of "}
                             + (subp.kind == SubprogramDecl::PROCEDURE ? "procedure" : "function")
                             + " '" + subp.spelling + "' that does not end on a static condition");
        return;
    }
    ++depth;
    m_entered = true;
    lowering.pushInlineFrame(&subp, env);
    lowering.restoreScope(base);
    lowering.hideFormals(subp);
    lowering.importUses(subp.uses);
    lowering.m_inlineFrames.back().liveScope = lowering.saveScope();
    lowering.m_inlinep = &env;
}

Lowering::BodyScope::~BodyScope() {
    m_lowering.deleteInlineEnv(m_env);
    if (!m_entered) return;
    m_lowering.m_inlineFrames.pop_back();
    m_lowering.m_inlinep = m_outerEnvp;
    m_lowering.restoreScope(m_outer);
    --m_lowering.m_functionDepth[&m_subp];
}

//! Whether the return type of a function has bounds. Without them, the values that are returned
//! have them.
bool Lowering::sizedReturn(const SubprogramDecl& subp, VType& type) {
    const TypeSpec& spec = subp.returnType;
    if ((!isUnconstrainedMark(spec.mark) || spec.hasRange || !spec.constraintMark.empty())
        && resolveType(spec, type) && type.dtp && type.isConstrained()) {
        return true;
    }
    type = VType{};
    return false;
}

//! Declare what the declarative part of the innermost body has, in source order, as a type may
//! name a constant before it. A body that runs as statements has real variables, which `initsp`
//! gives their values on each call. The one that is evaluated binds them in `env`. False after an
//! error.
bool Lowering::declareLocals(const SubprogramDecl& subp, InlineEnv& env, bool evaluated,
                             AstNodeStmt*& initsp) {
    InlineFrame& frame = m_inlineFrames.back();
    // A declaration of the body hides an outer one of its name, or one the body captures
    std::set<std::string> declared;
    for (const FormalDecl& formal : subp.formals) {
        for (const auto& name : formal.names) declared.insert(name.first);
    }
    const auto hideOuter = [&](const std::string& folded) {
        if (!declared.insert(folded).second) return;
        hideOuterName(folded);
        const auto captured = env.find(folded);
        if (captured == env.end()) return;
        if (captured->second.exprp) captured->second.exprp->deleteTree();
        env.erase(captured);
    };
    const auto addInit = [&](AstNodeStmt* stmtsp) {
        initsp = AstNode::addNextNull<AstNodeStmt, AstNodeStmt>(initsp, stmtsp);
    };
    const auto newLocal = [&](FileLine* flp, const std::string& name, const VType& type) {
        const std::string mangled = "__Vproc_" + std::to_string(++m_procVarSeq) + "__" + name;
        AstVar* const varp = new AstVar{flp, VVarType::VAR, mangled, type.dtp};
        traceDeclared(varp);
        m_modp->addStmtsp(varp);
        m_scope[name] = VarInfo{varp, type};
        frame.liveScope = saveScope();
        return varp;
    };
    const auto setLocal = [&](AstVar* varp, AstNodeExpr* valuep, const Expr* sourcep) {
        FileLine* const flp = varp->fileline();
        AstNodeStmt* const assignp
            = newVariableAssign(flp, new AstVarRef{flp, varp, VAccess::WRITE}, valuep);
        noteWrites(assignp, sourcep);
        addInit(takePendingFor(assignp));
    };
    std::size_t nextType = 0;
    std::size_t nextAlias = 0;
    const auto registerBefore = [&](int lineno) {
        while (true) {
            const TypeDecl* const typep
                = nextType < subp.types.size() ? &subp.types[nextType] : nullptr;
            const AliasDecl* const aliasp
                = nextAlias < subp.aliases.size() ? &subp.aliases[nextAlias] : nullptr;
            const bool typeFirst
                = typep
                  && (!aliasp
                      || std::make_pair(typep->flp->lineno(), typep->flp->firstColumn())
                             < std::make_pair(aliasp->flp->lineno(), aliasp->flp->firstColumn()));
            if (!typep && !aliasp) return;
            if ((typeFirst ? typep->flp : aliasp->flp)->lineno() > lineno) return;
            if (typeFirst) {
                ++nextType;
                hideOuter(typep->name);
                for (const auto& literal : typep->literals) eraseObject(literal.first);
                registerType(*typep);
                addInit(takePendingStmts());  // What its bounds count from
            } else {
                ++nextAlias;
                if (!aliasp->hasSignature) hideOuter(aliasp->name);
                registerAlias(*aliasp);
            }
        }
    };
    registerSubprograms(subp.subprograms, static_cast<int>(m_inlineFrames.size() - 1));
    for (const Decl& decl : subp.decls) {
        registerBefore(decl.flp->lineno());
        for (const auto& name : decl.names) hideOuter(name.first);
        frame.liveScope = saveScope();  // For a nested function that this one calls
        if (decl.kind == Decl::CONSTANT) {
            std::vector<RuntimeConst> runtimeConsts;
            emitConstant(decl.names, decl.type, decl.init.get(), decl.flp, false,
                         evaluated ? nullptr : &runtimeConsts);
            for (const RuntimeConst& rc : runtimeConsts) {
                for (size_t i = 0; i < rc.names.size(); ++i) {
                    AstVar* const varp = newLocal(rc.flp, rc.names[i].first, rc.type);
                    m_scope[rc.names[i].first].initp = decl.init.get();
                    setLocal(varp,
                             i + 1 == rc.names.size() ? rc.valuep : rc.valuep->cloneTree(false),
                             decl.init.get());
                }
            }
            addInit(takePendingStmts());  // Of a constant whose value is static
            continue;
        }
        VType type;
        if (!resolveType(decl.type, type)) return false;
        if (evaluated && type.kind == VType::LINE && !decl.init) {
            // The text that the body collects is not kept
            for (const auto& name : decl.names) m_foldedLines.insert(name.first);
            continue;
        }
        if (evaluated && (type.kind == VType::LINE || type.kind == VType::FILE)) {
            unsupportedError(decl.flp, "textio object, where elaboration needs the value");
            return false;
        }
        if (rejectUnmodelledObject(type, decl.flp)) return false;
        for (const auto& name : decl.names) {
            AstVar* const varp = evaluated ? nullptr : newLocal(decl.flp, name.first, type);
            if (varp) m_variables.insert(varp);
            if (decl.kind == Decl::FILE && !decl.init) continue;  // Not open
            AstNodeExpr* valuep = nullptr;
            if (decl.init) {
                CallCheck check{*this, {decl.init.get()}};
                // What a file declaration has is the name of the file, not a value
                valuep = decl.kind == Decl::FILE ? lowerExpr(*decl.init, &type)
                                                 : lowerValue(*decl.init, type, "initial value");
                if (!valuep && evaluated) return false;
                check.add(m_pendingStmtp);
                check.finish();
            }
            if (!valuep) valuep = makeDefaultValue(decl.flp, type);
            if (!evaluated) {
                setLocal(varp, valuep, decl.init.get());
                continue;
            }
            AstConst* const constp = evalConst(decl.flp, valuep);
            if (!constp) return false;
            bindName(env, name.first,
                     InlineBinding{nullptr, false, true, type, std::make_shared<EvalVar>(constp)});
        }
    }
    // A type or alias no declaration follows still belongs to the part
    registerBefore(INT_MAX);
    frame.liveScope = saveScope();  // A nested subprogram sees all of this part
    return true;
}

//! Expand a subprogram body as statements, once its formals are bound in `env`, which is
//! deleted here. A function (`fnp` set) leaves its result in `fnp->valuep`.
AstNodeStmt* Lowering::expandSubprogram(const Expr& callExpr, const SubprogramDecl& subp,
                                        InlineEnv& env, ScopeSave& base, FnExpansion* fnp) {
    VL_RESTORER(m_order);
    m_order = Order::UNKNOWN;
    VL_RESTORER(m_callCheckp);
    m_callCheckp = nullptr;
    const StatementSink sink{*this};
    // The statements of the enclosing expression's earlier calls stay out of this body
    AstNodeStmt* const outerPendingp = takePendingStmts();
    AstNodeStmt* resultp = nullptr;
    ReturnFrame frame;
    {
        const BodyScope body{*this, callExpr.flp, subp, env, base};
        AstJumpBlock* const endp = new AstJumpBlock{subp.flp, nullptr};
        frame.endp = endp;
        frame.function = fnp;
        frame.sized = fnp && body.entered() && sizedReturn(subp, frame.type);
        if (frame.sized) frame.resultp = newResultVar(subp.flp, subp.name, frame.type);
        if (!body.entered() || !declareLocals(subp, env, false, resultp)) {
            endp->deleteTree();
        } else {
            m_retFrames.push_back(frame);
            AstNodeStmt* bodysp = closeBlock(endp, lowerStmtList(subp.body));
            frame = m_retFrames.back();
            m_retFrames.pop_back();
            if (fnp) joinReturns(frame, bodysp);
            resultp = AstNode::addNextNull(resultp, bodysp);
        }
    }
    if (Speculation::errorCount()) discardPendingStmts();  // Of a statement that was dropped
    UASSERT_OBJ(!m_pendingStmtp, subp.flp, "Pending statements left behind by a subprogram body");
    m_pendingStmtp = outerPendingp;
    if (!fnp) return resultp;
    if (!frame.resultp || !resultp) {
        if (!Speculation::errorCount()) {
            unsupportedError(subp.flp, "function '" + subp.spelling + "' without a return value");
        }
        if (resultp) resultp->deleteTree();
        return nullptr;
    }
    fnp->valuep = new AstVarRef{subp.flp, frame.resultp, VAccess::READ};
    const VType& type = frame.type;
    if ((type.isVector() && type.elemWidth > 0) || type.kind == VType::RECORD) {
        fnp->type = type;
        noteCallType(callExpr, fnp->valuep, type);
    }
    return resultp;
}

AstVar* Lowering::newResultVar(FileLine* flp, const std::string& name, const VType& type) {
    // The function may be an operator, `"="`
    AstVar* const varp = new AstVar{
        flp, VVarType::VAR,
        "__Vret_" + std::to_string(++m_procVarSeq) + "__" + AstNode::encodeName(name), type.dtp};
    m_modp->addStmtsp(varp);
    return varp;
}

//! The type of a value that the function being run returns, whose return type has no bounds: that
//! is its base type, and the bounds are those of the value
VType Lowering::typeOfReturn(const Expr& value, AstNodeExpr* valuep) {
    const TypeSpec& declared = m_inlineFrames.back().declp->returnType;
    const Expr* literalp = &value;
    while (literalp->kind == Expr::PAREN && literalp->a) literalp = literalp->a.get();
    if (isLiteralSizedVector(declared, literalp)) {
        return sizedLiteralType(value.flp, declared.mark, valueWidth(valuep));
    }
    VType type = typeOfValue(value, valuep);
    if (!type.dtp || type.width != valueWidth(valuep)) type = typeOfDType(valuep->dtypep());
    VType base;
    if (!formalType(declared, base)) return type;
    if (isCharacterArray(base) && !isCharacterArray(type) && valuep->width() >= 8) {
        return stringType(value.flp, valuep->width() / 8);
    }
    if (type.typeName.empty()) {
        type.typeName = base.typeName;
        type.signing = base.signing;
        type.kwd = base.kwd;
    }
    return type;
}

//! Take the type of a value that a function without bounds in its return type returns. The bounds
//! are a part of the value, and `stmtsp` takes a statement that keeps them if they may differ from
//! those of other returns. False after an error.
bool Lowering::noteReturn(FileLine* flp, VType type, AstNodeStmt*& stmtsp) {
    holdOrigins(type);
    ReturnFrame& frame = m_retFrames.back();
    const bool first = !frame.resultp;
    if (first) {
        frame.type = type;
        frame.resultp = newResultVar(flp, "result", type);
    }
    // Widening the null string would give it characters
    if (type.width != frame.type.width && isCharacterArray(type)
        && std::min(type.width, frame.type.width) >= 8) {
        frame.padded = true;
        if (type.width > frame.type.width) frame.type = type;
        return true;
    }
    VType joined = frame.type;
    if (!joined.joinBounds(type)) {
        unsupportedError(flp, "function returns values of different lengths");
        return false;
    }
    const bool tracked = type.isVector() && type.hasBounds() && frame.type.hasBounds()
                         && type.ascending == frame.type.ascending;
    if (tracked) {
        // A variable tells the left bound, so the first one can stay
        frame.mixed |= !joined.hasBounds();
        joined.takeBounds(frame.type);
    }
    frame.type = joined;
    if (!tracked) return true;
    AstNodeExpr* const leftp = makeIndex(flp, type.left());
    if (!frame.leftp) {
        frame.leftp
            = newInternalVar(flp, "__Vleft_" + std::to_string(++m_procVarSeq), leftp->dtypep());
        m_modp->addStmtsp(frame.leftp);
        m_variables.insert(frame.leftp);
    }
    stmtsp = newVariableAssign(flp, new AstVarRef{flp, frame.leftp, VAccess::WRITE}, leftp);
    return true;
}

//! Give the result of a function the type that suits all its returns
void Lowering::joinReturns(ReturnFrame& frame, AstNodeStmt*& stmtsp) {
    const auto forAssigns = [&](const AstVar* varp, const auto& f) {
        std::vector<AstAssign*> assignps;
        for (AstNodeStmt* stmtp = stmtsp; stmtp; stmtp = VN_AS(stmtp->nextp(), NodeStmt)) {
            stmtp->foreach([&](AstAssign* assignp) {
                const AstVarRef* const refp = VN_CAST(assignp->lhsp(), VarRef);
                if (refp && refp->varp() == varp) assignps.push_back(assignp);
            });
        }
        for (AstAssign* const assignp : assignps) f(assignp);
    };
    if (frame.padded) {
        frame.type = stringType(frame.resultp->fileline(), frame.type.length());
        frame.resultp->dtypep(frame.type.dtp);
        forAssigns(frame.resultp, [&](AstAssign* assignp) {
            FileLine* const flp = assignp->fileline();
            assignp->rhsp(resizeExpr(assignp->rhsp()->unlinkFrBack(), frame.type, flp));
            assignp->lhsp()->dtypep(frame.type.dtp);
            assignp->dtypep(frame.type.dtp);
        });
        m_paddedVarps.insert(frame.resultp);
    }
    if (!frame.leftp) return;
    if (frame.mixed && frame.type.hasBounds() && !frame.padded) {
        FileLine* const flp = frame.leftp->fileline();
        m_heldOrigins.insert(frame.leftp);
        frame.type.setBounds(
            VBound{0, keepOrigin(new AstVarRef{flp, frame.leftp, VAccess::READ}, false)},
            frame.type.ascending, frame.type.length());
    } else {
        forAssigns(frame.leftp, [&](AstAssign* assignp) {
            if (assignp == stmtsp) {
                dropStmt(stmtsp, assignp);
            } else {
                assignp->unlinkFrBack()->deleteTree();
            }
        });
    }
}

//! The value that a return in a function gives, and its type. Null after an error.
AstNodeExpr* Lowering::returnValue(const Stmt& stmt, VType& type) {
    UASSERT(stmt.value, "Function return without a value passed the rule checks");
    if (m_retFrames.back().sized) {
        type = m_retFrames.back().type;
        return lowerValue(*stmt.value, type, "return value");
    }
    const TypeSpec& declared = m_inlineFrames.back().declp->returnType;
    if (formalType(declared, type)) sizeAggregateType(*stmt.value, type);
    if (type.dtp && type.isConstrained()) return lowerValue(*stmt.value, type, "return value");
    VType base;
    AstNodeExpr* const valuep = lowerExpr(*stmt.value, baseContext(*stmt.value, declared, base));
    if (valuep) type = typeOfReturn(*stmt.value, valuep);
    return valuep;
}

//! A return: the value goes to the result variable, and the rest of the body does not run
AstNodeStmt* Lowering::lowerReturn(const Stmt& stmt) {
    FileLine* const flp = stmt.flp;
    UASSERT(!m_retFrames.empty(), "Return outside a subprogram passed the rule checks");
    AstNodeStmt* headp = nullptr;
    if (m_retFrames.back().function) {
        VType type;
        AstNodeExpr* const valuep = returnValue(stmt, type);
        if (!valuep) return nullptr;
        if (!m_retFrames.back().sized && !noteReturn(flp, type, headp)) {
            valuep->deleteTree();
            return nullptr;
        }
        headp = AstNode::addNextNull(
            headp,
            newVariableAssign(flp, new AstVarRef{flp, m_retFrames.back().resultp, VAccess::WRITE},
                              resizeExpr(valuep, type, flp)));
        headp = takePendingFor(headp);
    } else {
        UASSERT(!stmt.value, "Procedure return with a value passed the rule checks");
    }
    return AstNode::addNextNull<AstNodeStmt, AstNodeStmt>(
        headp, new AstJumpGo{flp, m_retFrames.back().endp});
}

}  // namespace vhdlnative
