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
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vhdlnative {

void Lowering::emitConstant(const DeclaredNames& names, const TypeSpec& type, const Expr* initp,
                            FileLine* flp, bool deferredOk, std::vector<RuntimeConst>* runtimeOut,
                            const char* what) {
    if (!initp) {
        // A package body completes the constants its specification deferred
        if (!deferredOk) flp->v3error("VHDL: constant without a value.");
        // Its declaration may give its index ranges to an alias
        if (leavesRangeOpen(type)) return;
        const Speculation speculation;  // The body reports what is wrong
        const auto typep = std::make_shared<VType>();
        if (!resolveType(type, *typep)) return;
        for (const DeclaredName& name : names) m_designp->deferredConstants[name.declp] = typep;
        return;
    }
    if (runtimeOut && names.size() > 1 && hasToRun(*initp)) {
        // Each has a declaration of its own (IEEE 1076-2008 6.4.2.1), and so a call of its own
        for (const DeclaredName& name : names) {
            emitConstant({name}, type, initp, flp, deferredOk, runtimeOut, what);
        }
        return;
    }
    // An attribute specification may name nothing
    if (names.empty() || isUnreadAttribute(names.front().first)) return;
    ConstantTypeInfo info;
    if (!resolveConstantType(type, *initp, flp, info)) return;
    VType& constType = info.type;
    if (!lengthConforms(constType, *initp, what)) return;
    // The folders and real comparisons use the value of a real constant that is static
    double realVal = 0.0;
    const bool staticReal = info.realConstant && staticRealFold(*initp, realVal);
    if (staticReal) {
        checkRange(flp, what, constType, realVal);
        for (const DeclaredName& name : names) declareReal(name.declp, realVal, &constType);
        return;
    }
    if (info.intConstant && storeIntConstant(names, *initp, flp, constType, what)) return;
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
            checkLength(constType, *initp, valuep, what);
            runtimeOut->push_back(RuntimeConst{names, constType, valuep, flp});
            return;
        }
        unsupportedError(flp, what + " that is not static"s);
        valuep->deleteTree();
        return;
    }
    constp = VN_AS(checkRange(flp, what, constType, constp), Const);
    valuep = constp;
    // IEEE 1076-2008 5.3.2.2: an explicit value must have the declared type's length. The
    // checks above do not see the width of a literal or a simple designator; an
    // operator expression takes its width from the context instead.
    const bool sized = initp->kind == Expr::STRING_LIT || initp->kind == Expr::BITS_LIT
                       || initp->kind == Expr::NAME || initp->kind == Expr::SELECTED
                       || initp->kind == Expr::SLICE;
    if (sized && constType.width > 0 && valueWidth(valuep) != constType.width) {
        m_designp->lengthErrors.push_back(
            {m_modp, flp, "VHDL: "s + what + " does not have the type's length."});
        valuep->deleteTree();
        constp = VN_AS(makeDefaultValue(flp, constType), Const);
    }
    constp->dtypep(constType.dtp);
    for (size_t i = 0; i < names.size(); ++i) {
        const bool last = i + 1 == names.size();
        declareConstant(names[i].declp, last ? constp : constp->cloneTree(false), &constType);
    }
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
    if (unconstrainedVectorSpec(type) || (standardMark(type) == "string" && !type.hasRange)) {
        // An unconstrained vector or string takes its bounds from its initial value
        // (IEEE 1076-2008 5.3.2.2), so the value is folded before the type is fixed
        if (!formalType(type, constType)) return false;
        VType range = constType;
        constrainAggregateType(init, range);
        const bool bounded = range.isConstrained();
        valuep = lowerAnyLength(init, bounded ? &range : nullptr);
        if (!valuep) return false;
        // A null value keeps the bounds recorded while its expression was lowered
        if (!bounded) range = typeOfValue(init, valuep);
        if (AstConst* const foldedp = foldStatic(valuep)) {
            if (foldedp != valuep) valuep->deleteTree();
            valuep = foldedp;
            if (range.varies()) {
                std::string text = stringTextOfConst(foldedp);
                text.resize(text.find_last_not_of('\0') + 1);
                range = stringType(flp, static_cast<int>(text.size()));
                foldedp->deleteTree();
                valuep = makeStringConst(flp, text);
            }
        }
        holdOrigins(range);
        constrainArray(flp, constType, range);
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

//! Whether a number is in the range of its subtype (IEEE 1076-2008 5.2.1), as far as that is known
static bool fitsNumeric(const VType& type, double value) {
    if (type.isInt() && !type.isPhysical()) return value >= type.intLow && value <= type.intHigh;
    if (type.kind == VType::REAL && !type.scalarRange) return true;
    return value >= std::min(type.leftValue, type.rightValue)
           && value <= std::max(type.leftValue, type.rightValue);
}

//! Whether a value of any scalar type is in the range of its subtype
static bool fitsSubtype(const VType& type, const AstConst& constant) {
    int64_t number = 0;
    if (type.kind == VType::REAL) return fitsNumeric(type, constant.num().toDouble());
    if (type.isInt()) return !constValue(constant, number) || fitsNumeric(type, number);
    if (!type.scalarRange && type.kind != VType::ENUM) return true;
    const bool logic = type.kind == VType::LOGIC && !type.isBoolean();
    for (int64_t i = 0; i < type.rangeLength(); ++i) {
        const int position = static_cast<int>(type.indexAt(i).offset());
        // The model does not tell which value of std_logic it is that is not a level
        const bool level
            = !logic || std::string{"01LH"}.find("UX01ZWLH-"[position]) != std::string::npos;
        if (!level) return true;
        if (!constant.num().isFourState()
            && constant.num().toUInt() == static_cast<uint32_t>(scalarValue(type, position))) {
            return true;
        }
    }
    return false;
}

//! Report a value that is out of the range of its subtype. If it may never be computed, that is
//! only an error of the simulation that computes it.
bool Lowering::checkFits(FileLine* flp, const char* what, bool fits) {
    if (fits) return true;
    const std::string message
        = "VHDL: "s + what + " is out of the range of its subtype (IEEE 1076-2008 5.2.1)";
    if (mayNotRun()) {
        addPendingStmt(makeRuntimeErrorStmt(flp, new AstConst{flp, AstConst::BitTrue{}}, message));
        return true;
    }
    m_designp->lengthErrors.push_back({m_modp, flp, message + "."});
    return false;
}

//! Check the value that a declaration gives an object, if elaboration knows it. What follows an
//! error takes one that fits, as after an integer overflow.
AstNodeExpr* Lowering::checkRange(FileLine* flp, const char* what, const VType& type,
                                  AstNodeExpr* valuep) {
    if (!valuep || !(isDiscrete(type) || type.isPhysical() || type.kind == VType::REAL)) {
        return valuep;
    }
    AstConst* const constp = foldStatic(valuep);
    const bool fits = !constp || checkFits(flp, what, fitsSubtype(type, *constp));
    if (constp) constp->deleteTree();
    if (fits) return valuep;
    valuep->deleteTree();
    return makeDefaultValue(flp, type);
}
void Lowering::checkRange(FileLine* flp, const char* what, const VType& type, int64_t& value) {
    if (!checkFits(flp, what, fitsNumeric(type, static_cast<double>(value)))) value = type.intLow;
}
void Lowering::checkRange(FileLine* flp, const char* what, const VType& type, double& value) {
    if (!checkFits(flp, what, fitsNumeric(type, value))) value = type.leftValue;
}

//! Store an integer constant's folded value
bool Lowering::storeIntConstant(const DeclaredNames& names, const Expr& init, FileLine* flp,
                                const VType& constType, const char* what) {
    int64_t value = 0;
    if (!evalInt(init, value)) return false;
    checkRange(flp, what, constType, value);
    for (const DeclaredName& name : names) declareInteger(name.declp, value, &constType);
    return true;
}

//! Register the entity's generics as constants; bindings hold the bound actuals and
//! the rest fall back to their defaults. A probe binds only what a range needs.
//! An unconstrained vector generic: its bounds come from the actual at each instance
bool unconstrainedVectorSpec(const TypeSpec& spec) {
    return isVectorMark(standardMark(spec)) && !spec.hasRange && spec.indexConstraints.empty()
           && spec.memberConstraints.empty();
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
    const GenericMap map{inst.flp, "package '" + inst.baseName + "'", specp->generics,
                         nullptr,  inst.genericAssociations,          inst.subprogramActuals};
    return bindGenerics(map, parts.bindings);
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
    inner.variableSeqs() = variableSeqs();  // It adds variables to the same module
    inner.emitInstance(*package.instp, parts, table);
    variableSeqs() = inner.variableSeqs();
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
