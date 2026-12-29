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
// Elaborates VHDL package declarations and publishes their contents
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
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vhdlnative {

void Lowering::preScanIntConstants(const std::vector<Decl>& decls) {
    for (const Decl& decl : decls) {
        if (decl.kind != Decl::CONSTANT || !decl.init) continue;
        // The subprograms of this declarative part are not known yet
        const bool early = anyPart(*decl.init, [&](const Expr& expr) {
            if (expr.kind != Expr::CALL) return false;
            const SubprogramRef ref = calledRef(*expr.declp);
            return !ref.declp && !ref.standardp;
        });
        if (early) continue;
        if (!isPredefinedIntegerMark(standardMark(decl.type))) {
            const VType* const typep = findType(decl.type.declp);
            if (!typep || typep->kind != VType::INT) continue;
        }
        int64_t value = 0;
        if (!evalInt(*decl.init, value)) continue;
        Object object;
        object.kind = Object::EARLY;
        object.intValue = value;
        for (const DeclaredName& name : decl.names) declareObject(name.declp, Object{object});
    }
}

void Lowering::emitConstant(const DeclaredNames& names, const TypeSpec& type, const Expr* initp,
                            FileLine* flp, bool deferredOk,
                            std::vector<RuntimeConst>* runtimeOut) {
    if (!initp) {
        // A package body completes the constants its specification deferred
        if (!deferredOk) flp->v3error("VHDL: constant without a value.");
        return;
    }
    if (isUnreadAttribute(names.front().first)) return;
    if (deferredOk && deferUnresolvedConstant(names, type, *initp, flp)) return;
    ConstantTypeInfo info;
    if (!resolveConstantType(type, *initp, flp, info)) return;
    VType& constType = info.type;
    if (!lengthConforms(constType, *initp, "constant value")) return;
    // A packed constant of that many bits is copied once per write into it, so a memory
    // image is reported rather than folded
    if (constType.width > MAX_FOLD_CONST_WIDTH) {
        unsupportedError(flp, "constant value that is too wide to fold");
        return;
    }
    // The folders and real comparisons use the value of a real constant that is static
    double realVal = 0.0;
    const bool staticReal = info.realConstant && evalReal(*initp, realVal);
    if (info.realConstant && !staticReal && !runtimeOut) {
        unsupportedError(flp, "real constant value that is not static");
        return;
    }
    if (staticReal) {
        for (const DeclaredName& name : names) declareReal(name.declp, realVal, &constType);
        return;
    }
    if (info.intConstant && storeIntConstant(names, type, *initp, flp, constType)) return;
    if (!constType.dtp) {
        // An unconstrained array of records whose elements leave a member unconstrained
        // has no width until its aggregate supplies one
        unsupportedError(flp, "constant of an unresolved type");
        if (info.valuep) info.valuep->deleteTree();
        return;
    }
    AstNodeExpr* valuep = info.valuep;
    if (!valuep) valuep = lowerExpr(*initp, &constType);
    if (!valuep) return;
    if (AstConst* const foldedp = foldStatic(valuep)) {
        valuep->deleteTree();
        valuep = foldedp;
    }
    AstConst* constp = VN_CAST(valuep, Const);
    if (!constp) {
        if (runtimeOut) {
            runtimeOut->push_back(RuntimeConst{names, constType, valuep, flp});
            return;
        }
        unsupportedError(flp, "constant value that is not static");
        valuep->deleteTree();
        return;
    }
    // IEEE 1076-2008 5.3.2.2: an explicit value must have the declared type's length. The
    // checks above do not see the width of a literal or a simple designator; an
    // operator expression takes its width from the context instead.
    const bool sized = initp->kind == Expr::STRING_LIT || initp->kind == Expr::BITS_LIT
                       || initp->kind == Expr::NAME || initp->kind == Expr::SELECTED
                       || initp->kind == Expr::SLICE;
    if (sized && constType.width > 0 && valueWidth(valuep) != constType.width) {
        m_designp->lengthErrors.push_back(
            {m_modp, flp, "VHDL: constant value does not have the type's length."});
        valuep->deleteTree();
        constp = VN_AS(makeDefaultValue(flp, constType), Const);
    }
    constp->dtypep(constType.dtp);
    for (size_t i = 0; i < names.size(); ++i) {
        const bool last = i + 1 == names.size();
        declareConstant(names[i].declp, last ? constp : constp->cloneTree(false), &constType);
    }
}

//! Defer a constant initialized by a call whose body is not available yet
bool Lowering::deferUnresolvedConstant(const DeclaredNames& names, const TypeSpec& type,
                                       const Expr& init, FileLine* flp) {
    // A call whose body this pass cannot read: the body's pass completes the constant
    // rather than reporting the call. Only a function of the package itself has none yet.
    const bool lacksBody = anyPart(init, [&](const Expr& expr) {
        if (expr.kind != Expr::CALL) return false;
        const SubprogramRef ref = calledRef(expr);
        return ref.declp && !ref.declp->hasBody;
    });
    if (!lacksBody) return false;
    m_deferredConsts.push_back(DeferredConst{names, &type, &init, flp, m_unitp});
    return true;
}

//! Fix a constant's type from its declaration and initializer, lowering a value early
//! when the type depends on it
bool Lowering::resolveConstantType(const TypeSpec& type, const Expr& init, FileLine* flp,
                                   ConstantTypeInfo& info) {
    VType& constType = info.type;
    bool& intConstant = info.intConstant;
    bool& realConstant = info.realConstant;
    AstNodeExpr*& valuep = info.valuep;
    const AheadScope ahead{*this};
    if (isUnconstrainedVectorMark(type)
        || (standardMark(type) == "string" && !type.hasRange && type.constraintMark.empty())) {
        // An unconstrained vector or string takes its bounds from its initial value
        // (IEEE 1076-2008 5.3.2.2), so the value is folded before the type is fixed
        if (!formalType(type, constType)) return false;
        VType range = constType;
        constrainAggregateType(init, range);
        const bool bounded = range.isConstrained();
        valuep = lowerExpr(init, bounded ? &range : nullptr);
        if (!valuep) return false;
        // A null value keeps the bounds recorded while its expression was lowered
        if (!bounded) range = typeOfValue(init, valuep);
        if (AstConst* const foldedp = foldStatic(valuep)) {
            if (foldedp != valuep) valuep->deleteTree();
            valuep = foldedp;
        }
        holdOrigins(range);
        if (!constrainArray(flp, constType, range)) return false;
        intConstant = false;
    } else {
        if (!resolveType(type, constType)) return false;
        intConstant = constType.isInt();
        realConstant = constType.kind == VType::REAL;
        // The value gives the index ranges that the type leaves open (IEEE 1076-2008 5.3.2.2)
        if (!constType.isConstrained()) {
            VType sized = constType;
            sizeAggregateType(init, sized);
            if (!sized.isConstrained()) {
                valuep = lowerExpr(init, nullptr);
                if (!valuep) return false;
                const int width = valueWidth(valuep);
                VType valueType = typeOfValue(init, valuep);
                holdOrigins(valueType);
                if (AstConst* const foldedp = foldStatic(valuep)) {
                    valuep->deleteTree();
                    valuep = foldedp;
                }
                if (constType.kind != VType::RECORD || valueType.kind == VType::RECORD) {
                    constrainType(flp, sized, valueType);
                }
                if (!sized.isConstrained() || sized.width != width) {
                    unsupportedError(flp, "constant of a type with an unconstrained element");
                    valuep->deleteTree();
                    valuep = nullptr;
                    return false;
                }
            }
            constType = sized;
            intConstant = false;
        }
    }
    return true;
}

//! Store an integer constant's folded value, including its subtype range check
bool Lowering::storeIntConstant(const DeclaredNames& names, const TypeSpec& type, const Expr& init,
                                FileLine* flp, const VType& constType) {
    int64_t value = 0;
    if (!evalInt(init, value)) return false;
    // IEEE 1076-2008 5.2.1: the value is within its declared subtype's bounds. Only
    // a subtype of a predefined integer type carries bounds that are complete here
    // (a physical type is modelled as an integer too, without them).
    const VType* const subtypep = findType(type.declp);
    const bool integerSubtype
        = subtypep && subtypep->kind == VType::INT && !subtypep->isPhysical();
    if (integerSubtype && (value < subtypep->intLow || value > subtypep->intHigh)) {
        flp->v3error("VHDL: constant value is out of the range of subtype '" + type.mark
                     + "' (IEEE 1076-2008 5.2.1).");
        return true;  // The diagnostic ends this declaration
    }
    for (const DeclaredName& name : names) declareInteger(name.declp, value, &constType);
    return true;
}

//! Register the entity's generics as constants; bindings hold the bound actuals and
//! the rest fall back to their defaults. A probe binds only what a range needs.
//! An unconstrained vector generic: its bounds come from the actual at each instance
bool unconstrainedVectorSpec(const TypeSpec& spec) {
    const std::string& mark = standardMark(spec);
    const bool vectorMark = mark == "std_logic_vector" || mark == "std_ulogic_vector"
                            || mark == "bit_vector" || mark == "unsigned" || mark == "signed"
                            || mark == "u_unsigned" || mark == "u_signed";
    return vectorMark && !spec.hasRange && spec.constraintMark.empty()
           && spec.indexConstraints.empty() && spec.memberConstraints.empty();
}

//! Find the generic package of an instance and evaluate the actuals. False after an error.
bool Lowering::bindPackage(const PackageInstance& inst, PackageParts& parts) {
    for (const PackageUnit& pkg : *m_designp->packageUnitsp) {
        if (!inst.templatep || pkg.regionp != inst.templatep) continue;
        (pkg.isBody ? parts.bodyp : parts.specp) = &pkg;
    }
    const PackageUnit* const specp = parts.specp;
    if (!specp) {
        unsupportedError(inst.flp, "package instantiation of unknown '" + inst.baseName + "'");
        return false;
    }
    GenericBindings& bindings = parts.bindings;
    // Flatten the generics so a positional map can be matched by declaration order
    struct Item final {
        const GenericDecl* declp;  // Generic declaration of the item
        std::string folded;  // Folded name of the generic
    };
    std::vector<Item> items;
    for (const GenericDecl& gen : specp->generics)
        for (const auto& name : gen.names) items.push_back({&gen, name.first});
    const std::vector<PortAssoc>& assocs = inst.genericAssociations;
    for (const Item& item : items) {
        const GenericDecl& gen = *item.declp;
        if (!bindGenericSubprograms(inst.flp, gen, nullptr, inst.subprogramActuals)) {
            return false;
        }
        if (gen.isSubprogram) {
            bindings[item.folded].isSubprogram = true;
            continue;
        }
        const PortAssoc* assocp = nullptr;
        for (const PortAssoc& a : assocs) {
            if (a.formal == item.folded) assocp = &a;
        }
        if (!assocp || !assocp->actual) {
            if (!gen.init) {
                inst.flp->v3error("VHDL: package generic '" + item.folded + "' of '"
                                  + inst.baseName + "' is not bound in instance '" + inst.spelling
                                  + "'.");
                return false;
            }
            continue;  // The generic keeps its own default value
        }
        GenericBinding binding;
        if (gen.isType) {
            binding.isType = true;
            if (!resolveTypeActual(*assocp->actual, binding.typeValue)) {
                unsupportedError(assocp->flp, "generic type actual");
                return false;
            }
        } else {
            binding.isInt = evalInt(*assocp->actual, binding.intValue);
            binding.isReal = !binding.isInt && evalReal(*assocp->actual, binding.realValue);
            if (!binding.isInt && !binding.isReal) {
                unsupportedError(assocp->flp, "package generic actual that is not static");
                return false;
            }
        }
        bindings[item.folded] = binding;
    }
    return true;
}

//! Publish the specification and the body under the region of the instance, with the generics
//! bound
void Lowering::emitInstance(const PackageInstance& inst, PackageParts& parts,
                            PackageTable::Impl& table) {
    emitPackage(*parts.specp, *inst.regionp, table, &parts.bindings, inst.name);
    if (parts.bodyp) emitPackage(*parts.bodyp, *inst.regionp, table, &parts.bindings, inst.name);
}

//! Elaborate an instance that the unit being lowered declares. What its actuals need may not be
//! lowered yet when something asks for it first, so then a failure is no error.
bool Lowering::elaborateInner(InnerPackage& package, bool report) {
    if (package.state != InnerPackage::WAITING) return package.state == InnerPackage::DONE;
    package.state = InnerPackage::STARTED;
    PackageParts parts;
    bool bound = false;
    {
        // The actuals are of the declarative part, also if a body that is being lowered asks
        const ScopeGuard guard{*this};
        VL_RESTORER(m_inlinep);
        VL_RESTORER(m_materializeLocals);
        if (!m_inlineFrames.empty()) restoreScope(m_moduleScope);
        m_inlinep = &m_ownEnv;
        m_materializeLocals = false;
        if (report) {
            bound = bindPackage(*package.instp, parts);
        } else {
            const Trying trying{*this};
            bound = bindPackage(*package.instp, parts) && !trying.failed();
        }
    }
    if (!bound) {
        package.state = report ? InnerPackage::FAILED : InnerPackage::WAITING;
        return false;
    }
    Lowering inner{m_rootp, m_packagesp, nullptr, m_designp};
    inner.m_genericActuals = m_genericActuals;
    inner.m_packageModp = m_modp;
    PackageTable::Impl table;
    inner.emitInstance(*package.instp, parts, table);
    package.info = std::move(table.packages.at(package.instp->regionp));
    for (auto& entry : package.info.subprograms) {
        SubprogramRef& ref = entry.second;
        if (ref.unitp == package.instp->regionp) ref.scopep = &package.scope;
    }
    package.scope = scopeOfInstance(package.info);
    package.state = InnerPackage::DONE;
    return true;
}

//! Add what the instances of this unit declare to its scope, where the lowering of an instance
//! finds it that has one of the subprograms as an actual
void Lowering::declareInnerPackages() {
    for (auto& entry : m_innerPackages) {
        InnerPackage& package = entry.second;
        if (!elaborateInner(package, true)) continue;
        for (const auto& names : package.instp->regionp->all()) {
            for (const Declaration* const declp : names.second) {
                if (!declp->templatep) continue;
                const auto objectIt = package.info.objects.find(declp->templatep);
                if (objectIt != package.info.objects.end()) m_objects[declp] = objectIt->second;
                const auto typeIt = package.info.types.find(declp->templatep);
                if (typeIt != package.info.types.end()) m_types[declp] = typeIt->second;
                const auto subpIt = package.info.subprograms.find(declp->templatep);
                if (subpIt != package.info.subprograms.end()) {
                    m_subprograms[declp] = subpIt->second;
                }
            }
        }
    }
}

}  // namespace vhdlnative
