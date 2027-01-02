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
// Elaborates entity instances, generic specializations and port bindings
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Error.h"
#include "V3FileLine.h"
#include "V3VhdlNativeLower.h"
#include "V3VhdlNativeLowerImpl.h"

#include <algorithm>
#include <array>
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

void Lowering::freeInstanceBindings() {
    for (auto& entry : m_instanceBindings) {
        if (entry.second.valuep) entry.second.valuep->deleteTree();
    }
    m_instanceBindings.clear();
}

bool Lowering::registerGenerics(const std::vector<GenericDecl>& generics,
                                const GenericBindings* bindingsp, bool probe) {
    bool ok = true;
    bool unbound = false;  // A generic here has neither a binding nor a default
    for (const GenericDecl& gen : generics) {
        for (const Declaration* const declp : gen.subprogramps) {
            const auto it = m_genericActuals.find(declp);
            if (it != m_genericActuals.end()) m_subprograms[declp] = it->second;
        }
        for (const DeclaredName& name : gen.names) {
            if (unbound) continue;  // An earlier generic has no value, so nothing can elaborate
            if (gen.isType) {
                if (bindingsp) {
                    const auto it = bindingsp->find(name.first);
                    if (it != bindingsp->end() && it->second.isType) {
                        m_types[name.declp] = it->second.typeValue;
                        continue;
                    }
                }
                if (!probe) {
                    ok = false;  // A type generic has no elaboratable default
                    unbound = true;
                }
                continue;
            }
            if (gen.isSubprogram) {
                if (probe || (bindingsp && bindingsp->count(name.first))) continue;
                ok = false;  // A subprogram generic has no elaboratable default
                unbound = true;
                continue;
            }
            if (bindingsp) {
                const auto it = bindingsp->find(name.first);
                if (it != bindingsp->end()) {
                    if (it->second.isReal) {
                        declareReal(name.declp, it->second.realValue, &it->second.valueType);
                    } else if (it->second.isInt) {
                        VType declared;
                        const bool known = resolveType(gen.type, declared);
                        declareInteger(name.declp, it->second.intValue,
                                       known ? &declared : nullptr);
                    } else {
                        declareConstant(name.declp, it->second.valuep->cloneTree(false),
                                        &it->second.valueType);
                    }
                    continue;
                }
            }
            if (!gen.init) {
                ok = false;
                unbound = true;
                continue;
            }
            if (probe) {
                // The unit whose default this is reports what is wrong, if it needs the default
                const Speculation speculation;
                int64_t value = 0;
                double real = 0.0;
                if (staticIntFold(gen.init, value)) {
                    declareInteger(name.declp, value, nullptr);
                } else if (staticRealFold(*gen.init, real)) {
                    declareReal(name.declp, real);
                }
                continue;
            }
            emitConstant({name}, gen.type, gen.init.get(), gen.givenFlp ? gen.givenFlp : gen.flp,
                         false);
        }
    }
    return ok;
}

//! What a body of the package sees. The instances of a generic package share their declarations,
//! so a body of one has them in its scope. The other packages are found by the declaration.
const ScopeSave& Lowering::packageScope(const Region* unitp) const {
    const auto innerIt = m_innerPackages.find(unitp);
    if (innerIt != m_innerPackages.end()) return innerIt->second.scope;
    // A const folder may build a scope too
    PackageScope& entry = const_cast<Lowering&>(*this).m_packageScopes[unitp];
    if (entry.serial == m_packageSerial) return entry.scope;
    entry.serial = m_packageSerial;
    const PackageInfo& info = m_packagesp->packages.at(unitp);
    entry.scope = info.instance ? scopeOfInstance(info) : ScopeSave{};
    return entry.scope;
}

ScopeSave Lowering::scopeOfInstance(const PackageInfo& info) {
    ScopeSave scope;
    for (const auto& object : info.objects) scope.objects[object.first] = object.second;
    for (const auto& type : info.types) scope.types[type.first] = type.second;
    for (const auto& subp : info.subprograms) scope.subprograms[subp.first] = subp.second;
    return scope;
}

//! The package that a declaration is in, null if it is in none or that is not elaborated yet
const PackageInfo* Lowering::packageOf(const Declaration& decl) const {
    if (!decl.inp) return nullptr;
    const Region* const regionp = decl.inp->specp();
    const auto innerIt = m_innerPackages.find(regionp);
    if (innerIt != m_innerPackages.end()) {
        InnerPackage& package = const_cast<InnerPackage&>(innerIt->second);
        // A const folder may ask first too
        const bool done = const_cast<Lowering&>(*this).elaborateInner(package, false);
        return done ? &package.info : nullptr;
    }
    if (!m_packagesp) return nullptr;
    const auto it = m_packagesp->packages.find(regionp);
    return it == m_packagesp->packages.end() ? nullptr : &it->second;
}

//! Add what one more emission of a package publishes to its existing entry
static void mergePackageInfo(PackageInfo& dest, PackageInfo& info) {
    dest.modp = info.modp;
    for (const auto& object : info.objects) dest.objects[object.first] = object.second;
    for (const auto& type : info.types) dest.types[type.first] = type.second;
    for (const auto& subp : info.subprograms) dest.subprograms[subp.first] = subp.second;
}

Lowering::DeclSet Lowering::deferredNames() const {
    DeclSet names;
    for (const DeferredDecl& deferred : m_deferred) {
        if (deferred.ownerp != m_unitp) continue;
        if (deferred.typep) {
            names.insert(deferred.typep->declp);
        } else {
            for (const DeclaredName& name : deferred.constp->names) names.insert(name.declp);
        }
    }
    return names;
}

//! A constant of a package may call a function whose body is in the package body. Only the pass
//! of the body has its value, so the constant waits for that, and so does what names it.
bool Lowering::deferConstant(const Decl& decl) {
    if (!decl.init) return false;
    bool waits = anyPart(*decl.init, [&](const Expr& expr) {
        if (expr.kind != Expr::CALL) return false;
        const SubprogramRef ref = calledRef(expr);
        return ref.declp && !ref.declp->hasBody;
    });
    if (!waits && !m_deferred.empty()) {
        const DeclSet names = deferredNames();
        waits = dependsOn(*decl.init, names) || specNamesAny(decl.type, names);
    }
    if (waits) m_deferred.push_back(DeferredDecl{&decl, nullptr, m_unitp});
    return waits;
}

bool Lowering::deferType(const TypeDecl& decl) {
    if (m_deferred.empty() || !typeDeclNamesAny(decl, deferredNames())) return false;
    m_deferred.push_back(DeferredDecl{nullptr, &decl, m_unitp});
    return true;
}

//! Complete what this unit deferred, after its own constants, as the function may name one of
//! them. Only the unit that declared it can do so: the scope of another unit is not its own.
void Lowering::completeDeferred(const PackageUnit& pkg, const std::string& pubName) {
    std::vector<DeferredDecl> owned;
    std::vector<DeferredDecl> others;
    for (const DeferredDecl& deferred : m_deferred) {
        (deferred.ownerp == m_unitp ? owned : others).push_back(deferred);
    }
    m_deferred = std::move(others);
    for (const DeferredDecl& deferred : owned) {
        if (deferred.typep) {
            if (!deferType(*deferred.typep)) registerType(*deferred.typep);
            continue;
        }
        const Decl& decl = *deferred.constp;
        if (findObject(decl.names.front().declp)) continue;  // The package body declares it
        if (!deferConstant(decl)) emitPackageConstant(pkg, decl, pubName);
    }
}

//! The module for the objects of the package being emitted that are variables
AstNodeModule* Lowering::packageModule(const PackageUnit& pkg, const std::string& pubName) {
    if (!m_pkgp) m_pkgp = m_packageModp;
    if (!m_pkgp) {
        m_pkgp = new AstPackage{pkg.flp, encodedName(pubName), pkg.libname};
        m_pkgp->inLibrary(pkg.inLibrary);
        m_rootp->addModulesp(m_pkgp);
    }
    return m_pkgp;
}

//! Declare a constant of a package. Its value is a variable if it is only known when the model
//! starts, as where a function reads it from a file.
void Lowering::emitPackageConstant(const PackageUnit& pkg, const Decl& decl,
                                   const std::string& pubName) {
    if (!decl.init
        || (!callsAny(*decl.init, SubprogramDecl::VARIES) && !namesObject(*decl.init))) {
        emitConstant(decl.names, decl.type, decl.init.get(), decl.flp, !pkg.isBody);
        return;
    }
    VL_RESTORER(m_modp);
    m_modp = packageModule(pkg, pubName);
    emitModuleConstant(decl, m_packageModp ? "__Vpkg_" + pubName + "__" : "");
    if (m_packageModp) return;
    for (const DeclaredName& name : decl.names) {
        const Object* const objectp = findObject(name.declp);
        if (objectp && objectp->isVariable()) {
            m_designp->packageSignals[objectp->varp] = VN_AS(m_pkgp, Package);
        }
    }
}

//! Declare a signal of a package specification, as a variable in a package of its own
void Lowering::emitPackageSignal(const PackageUnit& pkg, const Decl& decl,
                                 const std::string& pubName) {
    VType type;
    if (!resolveType(decl.type, type)) return;
    if (rejectUnmodelledObject(type, decl.flp)) return;
    for (const DeclaredName& name : decl.names) {
        VL_RESTORER(m_modp);
        m_modp = packageModule(pkg, pubName);
        const std::string varName
            = m_packageModp ? "__Vpkg_" + pubName + "__" + name.first : name.first;
        AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, varName, type.dtp};
        traceDeclared(varp);
        m_pkgp->addStmtsp(varp);
        if (!isResolvedType(type)) m_designp->unresolvedSignals.insert(varp);
        if (!m_packageModp) m_designp->packageSignals[varp] = VN_AS(m_pkgp, Package);
        declareObject(name.declp, Object{varp, type});
        emitInitialValue(m_pkgp, varp, type, decl.init.get());
    }
    if (!m_pkgp) return;
    emitDefaultValues(m_pkgp);
    if (m_packageModp) return;  // foldInitialReads finds them there
    for (AstNode* stmtp = m_pkgp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
        AstInitialStatic* const initp = VN_CAST(stmtp, InitialStatic);
        AstAssign* const assignp = initp ? VN_CAST(initp->stmtsp(), Assign) : nullptr;
        if (!assignp || assignp->nextp() || !VN_IS(assignp->lhsp(), VarRef)) continue;
        if (!VN_IS(assignp->rhsp(), Const)) {
            AstConst* const foldedp = foldStatic(assignp->rhsp());
            if (!foldedp) continue;
            AstNodeExpr* const oldp = assignp->rhsp();
            oldp->replaceWith(foldedp);
            VL_DO_DANGLING(oldp->deleteTree(), oldp);
        }
        m_designp->packageSignalValues[VN_AS(assignp->lhsp(), VarRef)->varp()]
            = VN_AS(assignp->rhsp(), Const);
    }
}

//! What a package publishes, taken from the tables its emission filled; clears them
PackageInfo Lowering::publishedInfo() {
    PackageInfo info;
    m_types.forEach([&](const auto& entry) { info.types[entry.first] = entry.second; });
    m_objects.forEach([&](const auto& entry) {
        Object& object = info.objects[entry.first] = entry.second;
        object.unitp = m_unitp;
    });
    m_subprograms.forEach([&](const auto& entry) {
        SubprogramRef& ref = info.subprograms[entry.first] = entry.second;
        // The actual of a generic one has its own scope
        if (ref.scopep != &m_moduleScope) return;
        ref.unitp = m_unitp;
        ref.scopep = nullptr;
    });
    m_types.clear();
    m_objects.clear();
    return info;
}

void Lowering::emitPackage(const PackageUnit& pkg, const Region& region, PackageTable::Impl& table,
                           const GenericBindings* bindingsp, const std::string& instanceName) {
    const std::string& pubName = instanceName.empty() ? pkg.name : instanceName;
    m_unitp = &region;

    m_types.clear();
    m_objects.clear();
    ++m_packageSerial;  // A package scope built since the last one has other declarations
    m_enumDtypes.clear();
    m_exprTypes.clear();
    m_subprograms.clear();
    m_pkgp = nullptr;
    // A body continues its specification, which is always published first, see lowerPackages(); an
    // instance emits it directly before its body
    const auto specIt = table.packages.find(&region);
    if (pkg.isBody && specIt != table.packages.end()) {
        const PackageInfo& spec = specIt->second;
        m_pkgp = spec.modp;
        for (const auto& object : spec.objects) m_objects[object.first] = object.second;
        for (const auto& type : spec.types) m_types[type.first] = type.second;
        for (const auto& subp : spec.subprograms) m_subprograms[subp.first] = subp.second;
    }
    m_moduleScope = saveScope();
    // A generic package is emitted once per instance, with its generics already bound
    if (bindingsp) registerGenerics(pkg.generics, bindingsp, false);
    registerSubprograms(pkg.subprograms, -1);
    if (bindingsp) {
        // Those of the body call each other by their declarations in the generic package
        for (const SubprogramDecl& decl : pkg.subprograms) {
            m_designp->unpublishedSubprograms[decl.declp] = &decl;
        }
    }
    // The body of a subprogram evaluates against what this unit has declared before it, and not
    // against whatever the caller has (IEEE 1076-2008 12.2)
    m_moduleScope = saveScope();
    const auto emitDecl = [&](const Decl& decl) {
        if (decl.kind == Decl::SIGNAL) {
            emitPackageSignal(pkg, decl, pubName);
        } else if (!deferConstant(decl)) {
            emitPackageConstant(pkg, decl, pubName);
        }
    };
    elaborateInOrder(pkg, emitDecl, [this]() { m_moduleScope = saveScope(); });
    completeDeferred(pkg, pubName);

    PackageInfo info = publishedInfo();
    info.instance = !instanceName.empty();
    info.modp = m_pkgp;
    ++m_packageSerial;  // The package exports in the table change from here

    const auto existing = table.packages.find(&region);
    if (existing == table.packages.end()) {
        table.packages.emplace(&region, std::move(info));
        return;
    }
    // A package body (or a repeated declaration) adds to what is already published
    mergePackageInfo(existing->second, info);
}

bool Lowering::emitPrelude(const EntityUnit& entity, const Architecture& arch,
                           const GenericBindings* bindingsp) {
    m_subprograms.clear();
    // The binder has checked what is visible where, so these may be there from the start
    registerSubprograms(entity.subprograms, -1);
    registerSubprograms(arch.subprograms, -1);
    // The scope an inlined body evaluates against, taken before the first item that may
    // call a subprogram -- a type's range or a generic default -- and taken again below
    // after each item
    m_moduleScope = saveScope();

    // Generics are constants visible to the port clause and the architecture
    if (registerGenerics(entity.generics, bindingsp, false)) return true;
    m_modp = nullptr;
    m_objects.clear();
    m_types.clear();
    return false;
}

void Lowering::emitEntityDecls(const EntityUnit& entity) {
    int entityVarSeq = 0;
    const auto emitDecl = [&](const Decl& decl) {
        if (decl.kind == Decl::CONSTANT) {
            emitModuleConstant(decl, "__Vext_");
            return;
        }
        VType type;
        if (!resolveType(decl.type, type)) return;
        if (rejectUnmodelledObject(type, decl.flp)) return;
        for (const DeclaredName& name : decl.names) {
            const std::string mangled
                = "__Vext_" + std::to_string(++entityVarSeq) + "__" + name.first;
            AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, mangled, type.dtp};
            traceDeclared(varp);
            m_modp->addStmtsp(varp);
            declareObject(name.declp, Object{varp, type});
            if (decl.kind == Decl::VARIABLE) addSharedVariable(varp);
            if (decl.kind == Decl::SIGNAL && !isResolvedType(type)) {
                m_designp->unresolvedSignals.insert(varp);
            }
            emitInitialValue(m_modp, varp, type, decl.init.get());
        }
    };
    // A subprogram of this declarative part evaluates against what the unit has declared before
    // it (IEEE 1076-2008 12.2)
    elaborateInOrder(entity, emitDecl, [this]() { m_moduleScope = saveScope(); });
}

//! The value of an input that an instance in Verilog leaves open, or null if it is not known.
//! Nothing is reported, as no instance may need it.
std::shared_ptr<V3Number> Lowering::inputDefault(const VType& type, const Expr& init) {
    const Trying trying{*this};
    AstNodeExpr* const valuep
        = checkRange(init.flp, "port default", type, lowerValue(init, type, "port default"));
    AstConst* const constp = foldStatic(valuep);
    std::shared_ptr<V3Number> result;
    if (constp && !trying.failed()) result = std::make_shared<V3Number>(constp->num());
    if (constp) constp->deleteTree();
    if (valuep) valuep->deleteTree();
    return result;
}

void Lowering::emitPorts(const EntityUnit& entity, const PortBoundsMap* portBoundsp) {
    int pinNum = 0;
    for (const PortDecl& port : entity.ports) {
        if (port.isView) {
            emitViewPort(entity, port, pinNum);
            continue;
        }
        VType type;
        const VType* boundsp = nullptr;
        if (portBoundsp) {
            const auto it = portBoundsp->find(port.names.front().first);
            if (it != portBoundsp->end()) boundsp = it->second.get();
        }
        if (!resolveOpenType(port.type, boundsp, type)) continue;
        if (rejectUnmodelledObject(type, port.flp, /*allowUnconstrained:*/ true)) continue;
        if (port.dir == PortMode::INOUT && type.kind == VType::REAL) {
            unsupportedError(port.flp, "inout port of type real");
            continue;
        }
        if (!type.dtp) {
            unsupportedError(port.flp, "port of type '" + port.type.mark
                                           + "' has no resolvable index constraint");
            continue;
        }
        for (const DeclaredName& name : port.names) {
            m_memberNames.insert(name.first);
            // An inout port is a net: V3Tristate connects its drivers and converts it to
            // the input plus output-enable/output pins of the two-state model.
            const VVarType varType = port.dir == PortMode::INOUT ? VVarType::WIRE : VVarType::PORT;
            AstVar* const varp = new AstVar{port.flp, varType, name.first, type.dtp};
            traceDeclared(varp);
            const VDirection direction = port.dir == PortMode::INPUT    ? VDirection::INPUT
                                         : port.dir == PortMode::OUTPUT ? VDirection::OUTPUT
                                                                        : VDirection::INOUT;
            varp->direction(direction);
            // V3Tristate distinguishes a converted tristate input from an input that was
            // declared as one by comparing against the declared direction.
            varp->declDirection(direction);
            // The port list node the SV parser emits, so V3LinkDot marks the port and
            // records its pin number exactly as it does for a parsed ANSI port
            m_modp->addStmtsp(new AstPort{port.flp, ++pinNum, name.first});
            varp->pinNum(pinNum);
            // VHDL ports are signals, so procedural assignment is legal
            varp->declTyped(true);
            m_modp->addStmtsp(varp);
            declareObject(name.declp, Object{varp, type});
            m_designp->signalTypes[varp] = std::make_shared<VType>(type);
            if (!isResolvedType(type)) m_designp->unresolvedSignals.insert(varp);
            if (port.dir == PortMode::INPUT && port.init) {
                m_designp->inputDefaults[varp] = inputDefault(type, *port.init);
            }
            if (port.dir == PortMode::OUTPUT || (port.dir == PortMode::INOUT && port.init)) {
                AstNodeStmt* const initp
                    = port.init ? makeInitialAssign(varp, type, *port.init) : nullptr;
                if (port.init && findWeak(*port.init, true)) m_designp->weakDefaultps.insert(varp);
                if (initp || !port.init) m_defaultObjects.push_back({varp, type, initp});
            }
        }
    }
}

//! A leaf without a fixed width has no port of its own
bool Lowering::viewUnconstrained(const VType& obj, const ViewInfo& leaves) {
    return !obj.dtp
           || std::any_of(leaves.leaves.begin(), leaves.leaves.end(),
                          [](const ViewInfo::Leaf& leaf) { return !leaf.dtp; });
}

//! The name of the port of one leaf: the port name, then each step down to the leaf
static std::string viewLeafName(const std::string& portName, const ViewInfo::Leaf& leaf) {
    std::string out = portName;
    for (const ViewInfo::Step& step : leaf.path) {
        out += "__";
        if (!step.isIndex) {
            out += step.name;
        } else if (step.index < 0) {
            out += "m" + std::to_string(-step.index);
        } else {
            out += std::to_string(step.index);
        }
    }
    return out;
}

//! A view port: the body sees one record (or array) signal, which each leaf port feeds or is
//! fed from
void Lowering::emitViewPort(const EntityUnit& entity, const PortDecl& port, int& pinNum) {
    VType objType;
    ViewInfo view;
    if (!findPortView(port, objType, view)) return;
    FileLine* const flp = port.flp;
    if (viewUnconstrained(objType, view)) {
        unsupportedError(flp, "unconstrained element of an interface view");
        return;
    }
    if (std::any_of(view.leaves.begin(), view.leaves.end(),
                    [](const ViewInfo::Leaf& leaf) { return leaf.dir.isInout(); })) {
        unsupportedError(flp, "inout element of an interface view");
        return;
    }
    for (const DeclaredName& name : port.names) {
        m_memberNames.insert(name.first);
        AstVar* const recp = new AstVar{flp, VVarType::VAR, name.first, objType.dtp};
        traceDeclared(recp);
        m_modp->addStmtsp(recp);
        declareObject(name.declp, Object{recp, objType});
        emitInitialValue(m_modp, recp, objType, nullptr);
        for (const ViewInfo::Leaf& leaf : view.leaves) {
            const std::string portName = viewLeafName(name.first, leaf);
            AstVar* const varp = new AstVar{flp, VVarType::PORT, portName, leaf.dtp};
            traceDeclared(varp);
            if (leaf.type) noteBoundaryType(varp, *leaf.type);
            varp->direction(leaf.dir);
            varp->declDirection(leaf.dir);
            m_modp->addStmtsp(new AstPort{flp, ++pinNum, portName});
            varp->pinNum(pinNum);
            varp->declTyped(true);
            m_modp->addStmtsp(varp);
            const bool isInput = leaf.dir.isInput();
            AstSel* const selp = new AstSel{
                flp, new AstVarRef{flp, recp, isInput ? VAccess::WRITE : VAccess::READ},
                leaf.offset, leaf.width};
            selp->dtypep(leaf.dtp);
            AstVarRef* const portRefp
                = new AstVarRef{flp, varp, isInput ? VAccess::READ : VAccess::WRITE};
            AstAssign* const assignp = isInput ? new AstAssign{flp, selp, portRefp}
                                               : new AstAssign{flp, portRefp, selp};
            emitAssociation(flp, assignp);
        }
    }
}

//! The type of the object a view port declares, and the leaves of the view it names
bool Lowering::findPortView(const PortDecl& port, VType& objType, ViewInfo& view) {
    const TypeSpec& mark = port.viewMark;
    if (mark.hasRange || !mark.memberConstraints.empty()) {
        unsupportedError(port.flp, "constrained interface view");
        return false;
    }
    VType viewType;
    if (!findView(mark, port.viewConverse, viewType)) {
        port.flp->v3error("VHDL: '" + mark.mark + "' is not an interface view.");
        return false;
    }
    if (!port.viewArray) {
        if (port.type.isGiven()) {
            VType declared;
            if (!resolveType(port.type, declared) || declared.basep != viewType.basep) {
                port.flp->v3error("VHDL: view '" + mark.mark + "' is not a view of type '"
                                  + port.type.mark + "'.");
                return false;
            }
        }
        view = *viewType.viewp;
        objType = viewType;
        objType.viewp.reset();
        return true;
    }
    // Each element of the array gets its own copy of the view's leaves
    VType arrayType;
    if (!resolveType(port.type, arrayType)) return false;
    if (arrayType.kind != VType::ARRAY || !arrayType.elemp
        || arrayType.elemp->basep != viewType.basep) {
        port.flp->v3error("VHDL: view '" + mark.mark + "' is not a view of the elements of '"
                          + port.type.mark + "'.");
        return false;
    }
    for (int pos = 0; pos < arrayType.length(); ++pos) {
        ViewInfo::Step step;
        step.isIndex = true;
        const VBound index = arrayType.indexAt(pos);
        step.index = index.offset();
        const int base = arrayType.indexOffset(index) * arrayType.elemWidth;
        for (const ViewInfo::Leaf& leaf : viewType.viewp->leaves) {
            ViewInfo::Leaf copy = leaf;
            copy.path.insert(copy.path.begin(), step);
            copy.offset += base;
            view.leaves.push_back(std::move(copy));
        }
    }
    objType = arrayType;
    return true;
}

bool Lowering::findView(const TypeSpec& mark, bool converse, VType& out) const {
    const Declaration* declp = mark.declp;
    for (; declp && declp->aliasOfp; declp = declp->aliasOfp) converse ^= declp->converse;
    const VType* const typep = findType(declp);
    if (!typep || !typep->viewp) return false;
    out = *typep;
    if (converse) out.viewp = std::make_shared<const ViewInfo>(typep->viewp->converse());
    return true;
}

//! Whether a conversion on the formal side is one between vectors of one element type, so that it
//! can associate the port itself
static bool keepsBits(const Expr& conversion) {
    return conversion.kind == Expr::CONVERSION && isVectorMark(standardMark(conversion.declp));
}

static PortAssoc copyPortAssoc(const PortAssoc& in) {
    PortAssoc out;
    out.flp = in.flp;
    out.formal = in.formal;
    out.formalSpelling = in.formalSpelling;
    if (in.conversion) out.conversion = cloneExpr(*in.conversion);
    if (in.formalPart) out.formalPart = cloneExpr(*in.formalPart);
    if (in.actual) out.actual = cloneExpr(*in.actual);
    if (in.partDefault) out.partDefault = cloneExpr(*in.partDefault);
    return out;
}

//! The actual of one leaf: the actual of the whole port or element, selected down to the leaf
static ExprP selectLeaf(const Expr& actual, const ViewInfo::Leaf& leaf, size_t skipSteps) {
    ExprP out = cloneExpr(actual);
    for (size_t i = skipSteps; i < leaf.path.size(); ++i) {
        const ViewInfo::Step& step = leaf.path[i];
        ExprP next = std::make_unique<Expr>(step.isIndex ? Expr::INDEX : Expr::SELECTED);
        next->flp = actual.flp;
        if (step.isIndex) {
            ExprP indexp = std::make_unique<Expr>(Expr::INT_LIT);
            indexp->flp = actual.flp;
            indexp->intValue = step.index;
            next->args.push_back(std::move(indexp));
        } else {
            next->text = step.name;
            next->spelling = step.name;
        }
        next->a = std::move(out);
        out = std::move(next);
    }
    return out;
}

//! Whether the default of a declaration is the value of what is left open. That of an output is
//! the start value of its driver, and connects nothing (IEEE 1076-2008 6.5.6.3).
static bool givesDefault(const GenericDecl& decl) { return decl.init != nullptr; }
static bool givesDefault(const PortDecl& decl) { return decl.init && decl.dir == PortMode::INPUT; }

//! Give what is left open the default that the component has, which comes before the entity's
void Lowering::mapComponentAssocs(const Concurrent& conc) {
    m_genericAssocs.erase(&conc);
    m_portAssocs.erase(&conc);
    if (!conc.componentp) return;
    const auto map = [&](const std::vector<PortAssoc>& assocs, const auto& decls) {
        std::vector<PortAssoc> out;
        for (const PortAssoc& assoc : assocs) out.push_back(copyPortAssoc(assoc));
        for (const auto& decl : decls) {
            if (!givesDefault(decl)) continue;
            for (const auto& name : decl.names) {
                for (PortAssoc& assoc : out) {
                    if (assoc.formal == name.first && assoc.formalPart && !assoc.actual) {
                        assoc.partDefault = cloneExpr(*decl.init);
                    }
                }
                auto assocIt = std::find_if(out.begin(), out.end(), [&](const PortAssoc& assoc) {
                    return assoc.formal == name.first;
                });
                if (assocIt != out.end() && (assocIt->actual || assocIt->formalPart)) continue;
                if (assocIt == out.end()) assocIt = out.emplace(out.end());
                assocIt->flp = conc.flp;
                assocIt->formal = name.first;
                assocIt->formalSpelling = name.second;
                assocIt->actual = cloneExpr(*decl.init);
            }
        }
        return out;
    };
    m_genericAssocs[&conc] = map(conc.genericAssociations, conc.componentp->generics);
    m_portAssocs[&conc] = map(conc.associations, conc.componentp->ports);
}

//! The leaf ports of a view port are named `port__step__step`; an association of the whole
//! port, or of one of its elements, becomes one association per leaf port. `f(port) => x`
//! parses as part of a port `f`, and becomes a conversion on `port`
bool Lowering::expandViewAssocs(const Concurrent& conc, const EntityUnit* entityp) {
    if (!entityp) return true;
    std::vector<std::pair<std::string, const PortDecl*>> flat;
    std::map<std::string, std::string> spellings;
    for (const PortDecl& port : entityp->ports) {
        for (const auto& name : port.names) {
            flat.emplace_back(name.first, &port);
            spellings[name.first] = name.second;
        }
    }
    if (std::none_of(entityp->ports.begin(), entityp->ports.end(),
                     [](const PortDecl& port) { return port.isView; })) {
        return true;
    }
    std::vector<PortAssoc> out;
    for (const PortAssoc& assoc : instanceAssocs(conc)) {
        const std::string& formal = assoc.formal;
        const PortDecl* declp = nullptr;
        for (const auto& entry : flat) {
            if (entry.first == formal) declp = entry.second;
        }
        if (!declp || !declp->isView) {
            out.push_back(copyPortAssoc(assoc));
            continue;
        }
        VType objType;
        ViewInfo view;
        if (!findPortView(*declp, objType, view)) return false;
        // The entity reports it where it declares the port
        if (viewUnconstrained(objType, view)) return false;
        const Expr* const memberp = assoc.formalPart.get();
        if (memberp && (memberp->kind != Expr::SELECTED || memberp->a->kind != Expr::NAME)) {
            unsupportedError(assoc.flp, "part of an interface view port");
            return false;
        }
        bool found = !memberp;
        for (const ViewInfo::Leaf& leaf : view.leaves) {
            if (memberp && (leaf.path.front().isIndex || leaf.path.front().name != memberp->text))
                continue;
            found = true;
            PortAssoc part;
            part.flp = assoc.flp;
            part.formal = viewLeafName(formal, leaf);
            part.formalSpelling = viewLeafName(spellings[formal], leaf);
            if (assoc.actual) part.actual = selectLeaf(*assoc.actual, leaf, memberp ? 1 : 0);
            out.push_back(std::move(part));
        }
        if (!found) {
            assoc.flp->v3error("VHDL: view port '" + spellings[formal] + "' has no element '"
                               + memberp->spelling + "'.");
            return false;
        }
    }
    m_portAssocs[&conc] = std::move(out);
    return true;
}

const std::vector<PortAssoc>& Lowering::instanceAssocs(const Concurrent& conc) const {
    const auto it = m_portAssocs.find(&conc);
    return it != m_portAssocs.end() ? it->second : conc.associations;
}

void Lowering::emitArchitectureDecls(const Architecture& arch) {
    const auto emitDecl = [&](const Decl& decl) {
        if (decl.kind == Decl::CONSTANT) {
            emitModuleConstant(decl, "");
            return;
        }
        VType type;
        if (!resolveType(decl.type, type)) return;
        if (rejectUnmodelledObject(type, decl.flp)) return;
        for (const DeclaredName& name : decl.names) {
            m_memberNames.insert(name.first);
            AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, name.first, type.dtp};
            declareObject(name.declp, Object{varp, type});
            if (decl.kind == Decl::FILE) {
                m_modp->addStmtsp(varp);
                addSharedVariable(varp);
                AstNodeStmt* const openp
                    = decl.init ? makeFileOpen(decl.flp, varp, *decl.init, decl.fileMode.get())
                                : nullptr;
                if (openp) addInitial(m_modp, decl.flp, openp, varp);
                continue;
            }
            traceDeclared(varp);
            m_modp->addStmtsp(varp);
            if (decl.kind == Decl::VARIABLE) addSharedVariable(varp);
            if (decl.kind == Decl::SIGNAL && !isResolvedType(type)) {
                m_designp->unresolvedSignals.insert(varp);
            }
            emitInitialValue(m_modp, varp, type, decl.init.get());
        }
    };
    elaborateInOrder(arch, emitDecl, [this]() { m_moduleScope = saveScope(); });
}

//! Declare a constant outside a subprogram. One whose value is not static is a variable that
//! takes the value its initializer has when the declaration is elaborated (IEEE 1076-2008
//! 14.4.2.5): the declarations before it are initialized by then, and no process has run.
//! `prefix` keeps the variables of two regions apart; the architecture's have none.
void Lowering::emitModuleConstant(const Decl& decl, const std::string& prefix) {
    // A call that elaboration cannot evaluate runs as statements before the first process. What a
    // static one reports is not shown.
    VL_RESTORER(m_materializeLocals);
    m_materializeLocals = true;
    std::vector<RuntimeConst> runtimeConsts;
    emitConstant(decl.names, decl.type, decl.init.get(), decl.flp, false, &runtimeConsts);
    for (RuntimeConst& rc : runtimeConsts) {
        for (size_t i = 0; i < rc.names.size(); ++i) {
            const DeclaredName& name = rc.names[i];
            AstNodeExpr* const valuep
                = i + 1 == rc.names.size() ? rc.valuep : rc.valuep->cloneTree(false);
            if (prefix.empty()) m_memberNames.insert(name.first);
            const std::string varName
                = prefix.empty() ? name.first
                                 : prefix + std::to_string(++m_loopSeq) + "__" + name.first;
            AstVar* const varp = new AstVar{rc.flp, VVarType::VAR, varName, rc.type.dtp};
            traceDeclared(varp);
            m_modp->addStmtsp(varp);
            Object& object = declareObject(name.declp, Object{varp, rc.type});
            object.constant = true;
            object.initp = decl.init.get();
            m_designp->startConstps.insert(varp);
            AstNodeExpr* const lhsp = new AstVarRef{rc.flp, varp, VAccess::WRITE};
            AstNodeStmt* const assignp
                = newVariableAssign(rc.flp, lhsp, resizeExpr(valuep, rc.type, rc.flp));
            addInitial(m_modp, rc.flp, takePendingFor(assignp), varp);
        }
    }
    discardPendingStmts();
    // A constant is folded away, so one that an external name may read also gets a variable
    if (!prefix.empty()) return;
    for (const DeclaredName& name : decl.names) {
        const Object* const objectp = findObject(name.declp);
        if (!m_designp->externalConstants.count(name.first) || !objectp || objectp->isVariable()) {
            continue;
        }
        AstNodeExpr* const valuep = constantOf(decl.flp, *objectp);
        AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, name.first, valuep->dtypep()};
        m_modp->addStmtsp(varp);
        m_modp->addStmtsp(new AstInitialStatic{
            decl.flp,
            new AstAssign{decl.flp, new AstVarRef{decl.flp, varp, VAccess::WRITE}, valuep}});
    }
}

bool Lowering::emit(const EntityUnit& entity, const Architecture& arch, AstModule* modp,
                    const GenericBindings* bindingsp, const PortBoundsMap* portBoundsp) {
    m_modp = modp;
    m_entityName = entity.name;
    m_archName = arch.name;
    m_designp->regionps[modp->origName()] = arch.regionp;
    m_innerPackages.clear();
    for (const auto* const packagesp : {&entity.packages, &arch.packages}) {
        for (const PackageInstance* const instp : *packagesp) {
            m_innerPackages[instp->regionp].instp = instp;
        }
    }
    if (!emitPrelude(entity, arch, bindingsp)) return false;
    m_moduleScope = saveScope();
    emitPorts(entity, portBoundsp);
    emitEntityDecls(entity);
    m_actualDirection
        = portBoundsp
          || std::any_of(entity.generics.begin(), entity.generics.end(),
                         [this](const GenericDecl& gen) {
                             const Object* const objectp = findObject(gen.names[0].declp);
                             const VType* const typep = objectp ? objectp->typep() : nullptr;
                             return !gen.type.hasRange && typep && typep->isVector();
                         });
    emitArchitectureDecls(arch);
    declareInnerPackages();

    // Subprograms of the declarative part capture the module scope as it stands here
    m_moduleScope = saveScope();
    // The entity's own statement part drives the module as well
    const bool savedPassive = m_passive;
    m_passive = true;
    for (const auto& stmtp : entity.stmts) {
        // Only passive statements belong here (IEEE 1076-2008 3.2.4); an assignment is
        // reported where it lowers, which also covers one inside a process
        if (stmtp->kind == Concurrent::INSTANCE || stmtp->kind == Concurrent::BLOCK
            || stmtp->kind == Concurrent::GEN_FOR || stmtp->kind == Concurrent::GEN_IF) {
            stmtp->flp->v3error("VHDL: instance, block or generate in the entity statement "
                                "part (IEEE 1076-2008 3.2.4).");
            continue;
        }
        if (stmtp->kind == Concurrent::ASSIGN || stmtp->kind == Concurrent::COND_ASSIGN) {
            stmtp->flp->v3error("VHDL: assignment in the entity statement part.");
            continue;
        }
        emitConcurrent(*stmtp);
    }
    m_passive = savedPassive;
    for (const auto& stmtp : arch.stmts) emitConcurrent(*stmtp);
    emitDefaultValues(m_modp);
    foldInitialReads();
    emitTransactions();

    m_modp = nullptr;
    m_objects.clear();
    m_types.clear();
    return true;
}

//! Give an initializer that reads an object the object's own initial value where that is
//! static. A signal whose only driver is a constant is that constant to the later passes,
//! also where a declaration reads the value it had before.
void Lowering::foldInitialReads() {
    std::map<const AstVar*, AstConst*> values = m_designp->packageSignalValues;
    for (AstNode* stmtp = m_modp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
        AstInitialStatic* const initp = VN_CAST(stmtp, InitialStatic);
        if (!initp) continue;
        std::vector<AstVarRef*> reads;
        initp->foreach([&](AstVarRef* const refp) {
            if (refp->access().isWriteOrRW()) {
                values.erase(refp->varp());
            } else {
                reads.push_back(refp);
            }
        });
        bool replaced = false;
        for (AstVarRef* const refp : reads) {
            const auto it = values.find(refp->varp());
            if (it == values.end()) continue;
            refp->replaceWith(it->second->cloneTree(false));
            VL_DO_DANGLING(refp->deleteTree(), refp);
            replaced = true;
        }
        AstAssign* const assignp = VN_CAST(initp->stmtsp(), Assign);
        if (!assignp || assignp->nextp() || !VN_IS(assignp->lhsp(), VarRef)) continue;
        if (AstConst* const constp = replaced ? foldStatic(assignp->rhsp()) : nullptr) {
            AstNodeExpr* const oldp = assignp->rhsp();
            oldp->replaceWith(constp);
            VL_DO_DANGLING(oldp->deleteTree(), oldp);
        }
        if (AstConst* const constp = VN_CAST(assignp->rhsp(), Const)) {
            values[VN_AS(assignp->lhsp(), VarRef)->varp()] = constp;
        }
    }
}

//! Type marks whose subtype a generic's actual can be checked against directly
bool isBuiltinGenericMark(const std::string& mark) {
    static const char* const marks[]
        = {"integer",      "natural",    "positive",         "boolean",           "bit",
           "std_logic",    "std_ulogic", "std_logic_vector", "std_ulogic_vector", "bit_vector",
           "unsigned",     "signed",     "u_unsigned",       "u_signed",          "time",
           "delay_length", "real"};
    for (const char* const candidate : marks) {
        if (mark == candidate) return true;
    }
    return false;
}

//! Select the architecture whose generics and declarations an instance specializes
const Architecture* Lowering::selectInstanceArchitecture(const Concurrent& conc,
                                                         const EntityUnit& entity) {
    FileLine* const flp = conc.flp;
    if (!conc.architectureName.empty()) {
        const auto byName = m_designp->archsByName.find(entity.name);
        if (byName == m_designp->archsByName.end()
            || !byName->second.count(conc.architectureName)) {
            flp->v3error("VHDL: entity '" + entity.spelling + "' has no architecture '"
                         + conc.architectureName + "'.");
            return nullptr;
        }
        return byName->second.at(conc.architectureName);
    }
    const auto archIt = m_designp->archs.find(entity.name);
    if (archIt == m_designp->archs.end()) {
        flp->v3error("VHDL: entity '" + entity.spelling
                     + "' has no architecture to specialize for this instance.");
        return nullptr;
    }
    return archIt->second;
}

void Lowering::freeGenericBindings(GenericBindings& bindings) {
    for (auto& entry : bindings) {
        if (entry.second.valuep) entry.second.valuep->deleteTree();
    }
}

bool Lowering::bindTypeGeneric(const PortAssoc& assoc, const std::string& folded,
                               GenericBindings& bindings) {
    GenericBinding binding;
    binding.isType = true;
    if (!resolveTypeActual(*assoc.actual, binding.typeValue)) {
        unsupportedError(assoc.flp, "generic type actual");
        return false;
    }
    bindings[folded] = binding;
    return true;
}

//! Find what the generic subprograms stand for that a generic declares, which for a generic type
//! are its `=` and `/=`. `likep` is another declaration of the generic, which the actuals may be
//! for.
bool Lowering::bindGenericSubprograms(FileLine* flp, const GenericDecl& gen,
                                      const GenericDecl* likep,
                                      const std::vector<SubprogramActual>& actuals) {
    for (std::size_t i = 0; i < gen.subprogramps.size(); ++i) {
        const Declaration* const formalp = gen.subprogramps[i];
        const Declaration* const otherp
            = likep && i < likep->subprogramps.size() ? likep->subprogramps[i] : nullptr;
        SubprogramRef ref;
        for (const SubprogramActual& entry : actuals) {
            if (entry.formalp == formalp || entry.formalp == otherp) {
                ref = calledRef(*entry.actualp);
            }
        }
        if (!ref.declp && !ref.standardp) {
            unsupportedError(flp, "actual of the generic subprogram '" + formalp->name + "'");
            return false;
        }
        // The body keeps the scope of its declaration
        ref.part = -1;
        m_genericActuals[formalp] = ref;
    }
    return true;
}

//! Bind a generic to a constant of Verilog. What the value is has to be clear in both languages:
//! a number for an integer or a real, 0 or 1 for a scalar, and for a vector either all its bits or
//! an integer that fits.
bool Lowering::bindVerilogValue(const PortAssoc& assoc, VType declared, GenericBinding& binding) {
    FileLine* const flp = assoc.flp;
    const std::string& text = assoc.verilog;
    const auto refuse = [&](const std::string& why) {
        flp->v3error("VHDL: generic '" + assoc.formalSpelling + "' of type '"
                     + declared.basep->describe() + "' cannot be " + text + " of Verilog: " + why
                     + ".");
        return false;
    };
    const std::string what = "generic '" + assoc.formalSpelling + "'";
    const bool based = text.find('\'') != std::string::npos;
    if (text[0] == '"') {
        if (!declared.isString()) return refuse("it is a string");
        std::string value;
        for (std::size_t i = 1; i + 1 < text.size(); ++i) {
            if (text[i] == '\\') {  // \xNN
                value += static_cast<char>(std::stoi(text.substr(i + 2, 2), nullptr, 16));
                i += 3;
            } else {
                value += text[i];
            }
        }
        const int64_t length = static_cast<int64_t>(value.size());
        if (!declared.isConstrained()) {
            declared.setBounds(1, length, true);
            declared.setArrayWidth();
            declared.dtp = rangeDType(flp, declared);
        } else if (declared.rangeLength() != length) {
            return refuse("it has " + std::to_string(length) + " characters and the generic "
                          + std::to_string(declared.rangeLength()));
        }
        binding.valueType = declared;
        binding.valuep = makeStringConst(flp, value);
        return true;
    }
    binding.valueType = declared;
    if (declared.isString())
        return refuse("it is no string; a string needs a literal or type string");
    const bool isReal = !based && text.find_first_of(".en") != std::string::npos;
    if (isReal) {
        if (declared.kind != VType::REAL) return refuse("it is a real number");
        binding.isReal = true;
        binding.realValue = std::strtod(text.c_str(), nullptr);
        if (!std::isfinite(binding.realValue)) return refuse("it is not finite");
        checkRange(flp, what.c_str(), declared, binding.realValue);
        return true;
    }
    // An integer, or bits with the most significant one first
    std::string bits;
    bool isSigned = true;
    bool fill = false;  // '0 or '1
    if (based) {
        const V3Number num{flp, V3Number::VerilogNumberLiteral{}, text.c_str()};
        if (num.isAnyXZ()) return refuse("it has x or z bits");
        fill = num.autoExtend();
        isSigned = num.isSigned();
        for (int i = num.width() - 1; i >= 0; --i) bits += num.bitIs1(i) ? '1' : '0';
    } else {
        const int32_t value = static_cast<int32_t>(std::stoll(text));
        for (int i = 31; i >= 0; --i) bits += (value >> i) & 1 ? '1' : '0';
    }
    const auto valueOfBits = [&](int64_t& value) {
        const char upper = isSigned ? bits[0] : '0';
        value = upper == '1' ? -1 : 0;
        const std::size_t first = bits.find(upper == '1' ? '0' : '1');
        if (first != std::string::npos && bits.size() - first > 62) return false;
        for (std::size_t i = first; i < bits.size(); ++i) value = value * 2 + (bits[i] - '0');
        return true;
    };
    int64_t value = 0;
    if (declared.isInt() || declared.kind == VType::REAL) {
        if (declared.isPhysical()) {
            unsupportedError(flp, "generic of type '" + declared.basep->describe()
                                      + "' that Verilog sets");
            return false;
        }
        if (fill && bits == "1") return refuse("its width is not known");
        if (!valueOfBits(value)) return refuse("it is too large");
        if (declared.isInt()) {
            binding.isInt = true;
            binding.intValue = value;
            checkRange(flp, what.c_str(), declared, binding.intValue);
        } else {
            binding.isReal = true;
            binding.realValue = static_cast<double>(value);
            if (static_cast<int64_t>(binding.realValue) != value) {
                return refuse("type real cannot hold it exactly");
            }
            checkRange(flp, what.c_str(), declared, binding.realValue);
        }
        return true;
    }
    if (declared.kind == VType::LOGIC || declared.kind == VType::BIT || declared.isBoolean()) {
        if (bits.size() == 1) isSigned = false;
        if (!valueOfBits(value) || (value != 0 && value != 1)) {
            return refuse("it is neither 0 nor 1");
        }
        const int64_t position
            = value + (declared.kind == VType::LOGIC && !declared.isBoolean() ? 2 : 0);
        if (declared.scalarRange
            && (position < declared.staticLow() || position > declared.staticHigh())) {
            return refuse("it is out of the range of the subtype");
        }
        binding.valuep = makeBitsConst(flp, declared.dtp, value ? "1" : "0");
        return true;
    }
    if (declared.kind != VType::VECTOR || declared.isCharacter()) {
        unsupportedError(flp,
                         "generic of type '" + declared.basep->describe() + "' that Verilog sets");
        return false;
    }
    if (!declared.isConstrained()) {
        unsupportedError(flp, "generic of type '" + declared.basep->describe()
                                  + "' without a range that Verilog sets");
        return false;
    }
    const std::size_t length = static_cast<std::size_t>(declared.rangeLength());
    if (fill) {
        bits = std::string(length, bits[0]);
    } else if (bits.size() != length) {
        if (based) {
            return refuse("it has " + std::to_string(bits.size()) + " bits and the generic "
                          + std::to_string(length));
        }
        // An integer has no width that means anything in Verilog, so only its value counts
        const bool signedType = declared.dtp->isSigned();
        const char sign = bits[0];
        if (length < bits.size()) {
            const std::string upper = bits.substr(0, bits.size() - length + (signedType ? 1 : 0));
            if (upper.find(sign == '1' ? '0' : '1') != std::string::npos
                || (sign == '1' && !signedType)) {
                return refuse("it does not fit in " + std::to_string(length) + " bits");
            }
            bits = bits.substr(bits.size() - length);
        } else {
            if (sign == '1' && !signedType) return refuse("it is negative");
            bits = std::string(length - bits.size(), sign) + bits;
        }
    }
    binding.valuep = makeBitsConst(flp, declared.dtp, bits);
    return true;
}

//! Bind a generic that is an object to a static value
bool Lowering::bindValueGeneric(const GenericMap& map, const InstanceGeneric& item,
                                const PortAssoc& assoc, GenericBindings& bindings) {
    FileLine* const flp = map.flp;
    const GenericDecl& gen = *item.declp;
    const AheadScope ahead{*this};
    VType declared;
    bool haveType = false;
    {
        // The generics that precede this one have the values and types of this instance, also in
        // an entity that instantiates itself
        const ScopeGuard guard{*this};
        restoreScope(ScopeSave{});
        registerGenerics(map.generics, &bindings, true);
        const std::string& mark = standardMark(gen.type);
        if (unconstrainedVectorSpec(gen.type) || (mark == "string" && !gen.type.hasRange)) {
            haveType = formalType(gen.type, declared);
        } else {
            haveType = (isBuiltinGenericMark(mark) || mark == "string" || findType(gen.type.declp))
                       && resolveType(gen.type, declared);
        }
    }
    if (haveType && !assoc.actual) {
        GenericBinding binding;
        if (!bindVerilogValue(assoc, declared, binding)) return false;
        bindings[item.folded] = binding;
        return true;
    }
    if (haveType && !declared.isConstrained()) {
        // What the declared type leaves open comes from the actual, as for a port of that type
        sizeAggregateType(*assoc.actual, declared);
        AstNodeExpr* const valuep
            = declared.isConstrained() ? nullptr : lowerExpr(*assoc.actual, nullptr);
        if (valuep) {
            constrainType(flp, declared, typeOfLowered(*assoc.actual, valuep));
            valuep->deleteTree();
        }
        haveType = declared.isConstrained();
    }
    if (!haveType && isBuiltinGenericMark(standardMark(gen.type))) {
        unsupportedError(gen.flp, "generic of type '" + gen.type.mark + "'");
        return false;
    }
    if (!haveType) {
        unsupportedError(assoc.flp, "generic of type '" + gen.type.mark + "'");
        return false;
    }
    if (!lengthConforms(declared, *assoc.actual, "generic actual")) return false;
    GenericBinding binding;
    binding.valueType = declared;
    bool bound = false;
    if (declared.isInt()) {
        bound = evalInt(*assoc.actual, binding.intValue);
        if (bound) { checkRange(assoc.flp, "generic actual", declared, binding.intValue); }
        binding.isInt = bound;
    } else if (declared.kind == VType::REAL) {
        bound = staticRealFold(*assoc.actual, binding.realValue);
        if (bound) checkRange(assoc.flp, "generic actual", declared, binding.realValue);
        binding.isReal = bound;
    }
    if (!bound) {
        AstNodeExpr* const valuep = lowerExpr(*assoc.actual, &declared);
        AstConst* const foldedp = valuep ? foldStatic(valuep) : nullptr;
        if (foldedp) {
            if (declared.width > 0 && valueWidth(foldedp) != declared.width) {
                assoc.flp->v3error("VHDL: generic actual does not have the generic's length.");
                foldedp->deleteTree();
                valuep->deleteTree();
                return false;
            }
            valuep->deleteTree();
            binding.valuep
                = VN_AS(checkRange(assoc.flp, "generic actual", declared, foldedp), Const);
            bound = true;
        } else {
            if (valuep) valuep->deleteTree();
            if (!Speculation::errorCount()) {
                unsupportedError(assoc.flp, "generic actual that is not static");
            }
            return false;
        }
    }
    bindings[item.folded] = binding;
    return true;
}

bool Lowering::bindOneGeneric(const GenericMap& map, const InstanceGeneric& item,
                              const PortAssoc* assocp, GenericBindings& bindings) {
    const GenericDecl& gen = *item.declp;
    // An instance of a component gives the generics of that their actuals
    const GenericDecl* likep = nullptr;
    if (map.componentp) {
        for (const GenericDecl& like : *map.componentp) {
            if (like.names.front().first == gen.names.front().first) likep = &like;
        }
    }
    if (!bindGenericSubprograms(map.flp, gen, likep, map.subprogramActuals)) return false;
    if (gen.isSubprogram) {
        bindings[item.folded].isSubprogram = true;
        return true;
    }
    if (!assocp || (!assocp->actual && assocp->verilog.empty())) {
        if (!gen.init) {
            map.flp->v3error("VHDL: generic '" + item.spelling + "' of " + map.what
                             + " has no default value and no association.");
            return false;
        }
        return true;
    }
    if (gen.isType) return bindTypeGeneric(*assocp, item.folded, bindings);
    return bindValueGeneric(map, item, *assocp, bindings);
}

//! Bind every generic of an entity or a package against the associations of the instance
bool Lowering::bindInstanceGenerics(const Concurrent& conc, const EntityUnit& entity,
                                    GenericBindings& bindings) {
    const auto mappedIt = m_genericAssocs.find(&conc);
    const GenericMap map{conc.flp,
                         "entity '" + entity.spelling + "'",
                         entity.generics,
                         conc.componentp ? &conc.componentp->generics : nullptr,
                         mappedIt == m_genericAssocs.end() ? conc.genericAssociations
                                                           : mappedIt->second,
                         conc.subprogramActuals};
    if (bindGenerics(map, bindings)) return true;
    freeGenericBindings(bindings);
    return false;
}

bool Lowering::bindGenerics(const GenericMap& map, GenericBindings& bindings) {
    std::vector<InstanceGeneric> items;
    for (const GenericDecl& gen : map.generics) {
        for (const auto& name : gen.names) items.push_back({&gen, name.first, name.second});
    }
    // The names that a component declares are not those of the entity
    for (const PortAssoc& assoc : map.assocs) {
        if (std::none_of(items.begin(), items.end(), [&](const InstanceGeneric& item) {
                return item.folded == assoc.formal;
            })) {
            assoc.flp->v3error("VHDL: " + map.what + " has no generic '" + assoc.formalSpelling
                               + "'.");
            return false;
        }
    }
    for (const InstanceGeneric& item : items) {
        const PortAssoc* assocp = nullptr;
        for (const PortAssoc& assoc : map.assocs) {
            if (assoc.formal == item.folded) assocp = &assoc;
        }
        if (!bindOneGeneric(map, item, assocp, bindings)) return false;
    }
    return true;
}

//! Bind an instance's generics and its unconstrained port ranges, and return the module
//! specialized for that binding; the base module when there is nothing to bind
AstModule* Lowering::specializeInstance(const Concurrent& conc, const EntityUnit& entity,
                                        AstModule* basep, const PortBoundsMap& portBounds) {
    FileLine* const flp = conc.flp;
    const Architecture* const archp = selectInstanceArchitecture(conc, entity);
    if (!archp) return nullptr;
    GenericBindings bindings;
    if (!bindInstanceGenerics(conc, entity, bindings)) return nullptr;
    if (bindings.empty() && portBounds.empty()) {
        // Nothing to bind: an instance uses the entity's own module
        m_designp->baseUsed.insert(entity.name);
        const auto it = m_designp->postponed.find(basep);
        if (it != m_designp->postponed.end()) {
            const Architecture& arch = *it->second;
            m_designp->postponed.erase(it);  // First, as it may instantiate itself
            Lowering{m_rootp, m_packagesp, m_modulesp, m_designp}.emit(entity, arch, basep,
                                                                       nullptr, nullptr);
        }
        return basep;  // m_instanceBindings is already empty
    }
    SpecKey key;
    key.entity = entity.name;
    // portPart is kept separate so a coverage test can distinguish port specializations
    if (!portBounds.empty()) {
        key.portPart += "|ports";
        for (const auto& entry : portBounds) {
            key.portPart += "|" + entry.first + "=" + entry.second->keyText();
        }
    }
    key.arch = archp->name;
    for (const auto& entry : bindings) {
        // A length before each text, as a value can hold any character
        const std::string text = entry.second.keyText();
        key.genericPart += "|" + entry.first + "=" + std::to_string(text.size()) + ":" + text;
    }
    for (const GenericDecl& gen : entity.generics) {
        for (const Declaration* const declp : gen.subprogramps) {
            // Unique per actual subprogram declaration within this run. The instances of a
            // package share theirs, and one that no package declares may read other
            // constants in each unit or generate iteration.
            const SubprogramRef& ref = m_genericActuals.at(declp);
            key.genericPart
                += "|subp:" + cvtToHex(ref.declp) + cvtToHex(ref.standardp) + cvtToHex(ref.unitp);
            if (ref.scopep) {
                const ScopeSave& scope = *ref.scopep;
                for (const size_t identity : {scope.objects.identity(), scope.types.identity(),
                                              scope.subprograms.identity()}) {
                    key.genericPart += ":" + std::to_string(identity);
                }
            }
        }
    }
    auto& cache = m_designp->specializations;
    const auto found = cache.find(key);
    if (found != cache.end()) {
        AstModule* const cachedp = found->second;
        // The port map of this instance still lowers its defaults: keep the bindings
        m_instanceBindings = std::move(bindings);
        return cachedp;  // Null when an earlier specialization of this key failed
    }
    // Only a statement that keeps lowering the same entity without bound recurses; a chain
    // of distinct entities nests with a different binding each level (IEEE 1076-2008 5.2.2.1)
    int& active = m_designp->specActive[entity.name];
    if (active >= 32) {
        unsupportedError(flp, "generic binding recursion that does not terminate");
        freeGenericBindings(bindings);
        return nullptr;
    }
    ++active;
    AstModule* const specp = new AstModule{
        entity.flp, encodedName(entity.name) + "__Vspec" + std::to_string(++m_designp->specSeq),
        entity.libname};
    specp->inLibrary(entity.inLibrary);
    m_rootp->addModulesp(specp);
    Lowering child{m_rootp, m_packagesp, m_modulesp, m_designp};
    child.m_genericActuals = m_genericActuals;
    const bool ok = child.emit(entity, *archp, specp, bindings.empty() ? nullptr : &bindings,
                               portBounds.empty() ? nullptr : &portBounds);
    --active;
    // The port map of this instance still lowers its defaults: keep the bindings
    m_instanceBindings = std::move(bindings);
    cache[key] = ok ? specp : nullptr;
    return ok ? specp : nullptr;
}

bool Lowering::resolveTypeActual(const Expr& actual, VType& out) {
    if (actual.declp) return resolveDeclaredType(specOf(actual, actual.flp), out);
    if (actual.kind == Expr::SLICE && actual.a->declp) {
        TypeSpec spec = specOf(*actual.a, actual.flp);
        spec.hasRange = true;
        spec.ascending = actual.text == "to";
        spec.left = cloneExpr(*actual.b);
        spec.right = cloneExpr(*actual.c);
        return resolveDeclaredType(spec, out);
    }
    return false;
}

static bool constrainsType(const VType& type, const std::vector<const TypeSpec*>& levels,
                           size_t level = 0);

//! Whether a record constraint gives every index range that the elements leave open
static bool constrainsMembers(const VType& type,
                              const std::vector<TypeSpec::MemberConstraint>& members) {
    const std::vector<VField>& fields = type.fields.data();
    return std::all_of(fields.begin(), fields.end(), [&](const VField& field) {
        if (field.type->isConstrained()) return true;
        const auto it = std::find_if(
            members.begin(), members.end(),
            [&](const TypeSpec::MemberConstraint& member) { return member.name == field.name; });
        if (it == members.end()) return false;
        if (field.type->kind == VType::RECORD) return constrainsMembers(*field.type, it->nested);
        if (it->open && !field.type->dtp) return false;
        std::vector<const TypeSpec*> levels;
        for (const TypeSpec& element : it->elementConstraints) levels.push_back(&element);
        return !field.type->elemp || constrainsType(*field.type->elemp, levels);
    });
}

//! Whether the constraints of an array and its elements, outermost first, give every index
//! range that the type leaves open
static bool constrainsType(const VType& type, const std::vector<const TypeSpec*>& levels,
                           size_t level) {
    if (type.isConstrained()) return true;
    const TypeSpec* const specp = level < levels.size() ? levels[level] : nullptr;
    if (type.kind == VType::RECORD) {
        return specp && constrainsMembers(type, specp->memberConstraints);
    }
    if (!type.dtp && (!specp || !specp->hasRange)) { return false; }
    return !type.elemp || constrainsType(*type.elemp, levels, level + 1);
}

bool Lowering::leavesRangeOpen(const TypeSpec& spec) const {
    VType base;
    if (!spec.objectName.empty() || !formalType(spec, base)) return false;
    std::vector<const TypeSpec*> levels{&spec};
    for (const TypeSpec& element : spec.indexConstraints) levels.push_back(&element);
    return !constrainsType(base, levels);
}

void Lowering::constrainType(FileLine* flp, VType& type, const VType& from) const {
    if (type.isConstrained()) return;
    if (type.kind == VType::RECORD) {
        for (VField& field : type.fields.mutate()) {
            const int position = from.indexOf(field.name);
            if (position < 0) continue;
            field.type = std::make_shared<VType>(*field.type);
            constrainType(flp, *field.type, *from.fields[position].type);
            field.width = field.type->width;
        }
        finalizeRecordFields(flp, type);
        return;
    }
    if (type.elemp && from.elemp) {
        type.elemp = std::make_shared<VType>(*type.elemp);
        constrainType(flp, *type.elemp, *from.elemp);
        type.elemWidth = type.elemp->width;
    }
    if (!type.dtp && type.elemWidth > 1 && from.kind != VType::ARRAY) {
        // Of a packed value only the length is known, so the index subtype gives its bounds
        type.setBounds(type.indexLeft, type.indexAscending, from.width / type.elemWidth);
    } else if (!type.dtp) {
        type.takeBounds(from);
    }
    type.setArrayWidth();
    type.dtp = rangeDType(flp, type);
}

//! As resolveType, where `boundsp` gives the index ranges that the indication leaves open
bool Lowering::resolveOpenType(const TypeSpec& spec, const VType* boundsp, VType& out) {
    if (boundsp && unconstrainedVectorSpec(spec)) {
        out = unconstrainedVectorType(spec.declp);
    } else if (!resolveType(spec, out)) {
        return false;
    }
    if (boundsp) constrainType(spec.flp, out, *boundsp);
    limitSize(spec.flp, out);
    return true;
}

bool Lowering::derivePortType(const EntityUnit& entity, const Concurrent& conc,
                              const PortDecl& port, VType& out) {
    const std::string& portName = port.names.front().first;
    std::vector<const PortAssoc*> assocs;
    for (const PortAssoc& assoc : instanceAssocs(conc)) {
        if (assoc.formal == portName) assocs.push_back(&assoc);
    }
    VType base;
    formalType(port.type, base);
    const auto valueType = [&](const Expr& value, const VType& openType, VType& type) {
        type = openType;
        {
            const TypeProbe probe{*this};
            const AheadScope ahead{*this};
            sizeAggregateType(value, type);
        }
        if (type.isConstrained() && !type.countsFromOrigin()) return true;
        if (!typeOfUnused(value, type)) return false;
        refuseLength(value.flp, type);
        return true;
    };
    const auto fits = [&](const VType& type) {
        return base.kind == VType::RECORD ? type.kind == VType::RECORD : type.isVector();
    };
    if (assocs.empty() || (assocs.size() == 1 && !assocs[0]->actual && !assocs[0]->formalPart)) {
        // An input port without an actual takes its declared default, whose type fixes the range
        if (!port.init) {
            if (assocs.empty()) {
                unsupportedError(port.flp, "unconstrained port '" + port.names.front().second
                                               + "' with no association");
            } else {
                unsupportedError(assocs[0]->flp, "open unconstrained port with no default value");
            }
            return false;
        }
        if (!valueType(*port.init, base, out)) return false;
        if (fits(out)) return true;
        unsupportedError(assocs.empty() ? port.flp : assocs[0]->flp,
                         "default value of an unconstrained port");
        return false;
    }
    if (!assocs[0]->formalPart) {
        // Another association of the port is reported when it is bound
        if (!valueType(*assocs[0]->actual, base, out)) return false;
        if (fits(out)) return true;
        unsupportedError(assocs[0]->flp, "actual associated with an unconstrained port");
        return false;
    }
    // The parts of the port give each range they index (IEEE 1076-2008 5.3.2.2, 6.5.6.3)
    out = cloneArrayChain(base);
    size_t dimensions = 0;  // Whose ranges an earlier association began
    for (const PortAssoc* const assocp : assocs) {
        if (!assocp->formalPart) continue;
        const Expr* stepp = assocp->formalPart.get();  // The selection from the port itself
        while (stepp->a->kind != Expr::NAME) stepp = stepp->a.get();
        const bool last = stepp == assocp->formalPart.get();
        const auto takeType = [&](VType& part) {
            if (part.isConstrained()) return true;
            VType actual;
            if (!last || !assocp->actual) {
                unsupportedError(assocp->flp, last ? "open part of an unconstrained port"
                                                   : "part of an unconstrained element of a port");
                return false;
            }
            if (!valueType(*assocp->actual, part, actual)) return false;
            if (part.kind == VType::RECORD ? actual.kind != VType::RECORD : !actual.isVector()) {
                unsupportedError(assocp->flp, "actual associated with an unconstrained port");
                return false;
            }
            constrainType(assocp->flp, part, actual);
            return true;
        };
        if (out.kind == VType::RECORD) {
            // A name that is no element is reported when the port is bound
            const int position = stepp->kind == Expr::SELECTED ? out.indexOf(stepp->text) : -1;
            if (position < 0) continue;
            VField& field = out.fields.mutate()[position];
            field.type = std::make_shared<VType>(*field.type);
            if (!takeType(*field.type)) return false;
            continue;
        }
        const bool slice = stepp->kind == Expr::SLICE;
        VType* levelp = &out;
        for (size_t k = 0; k < (slice ? 1 : stepp->args.size()); ++k) {
            if (stepp->kind == Expr::SELECTED || !levelp->isVector()) break;  // As above
            int64_t left = 0;
            int64_t right = 0;
            if (slice ? !staticIndexesFold(stepp->b, stepp->c, left, right)
                      : !staticIntFold(stepp->args[k], left)) {
                unsupportedError(assocp->flp, "non-static port association range");
                return false;
            }
            if (!slice) right = left;
            const bool ascending = !slice || stepp->text == "to";
            if (k == dimensions) {
                ++dimensions;
                levelp->setBounds(left, right, ascending);
            } else if (levelp->ascending != ascending) {
                unsupportedError(assocp->flp, "mixed directions on an unconstrained port");
                return false;
            } else {
                const auto outer = [&](int64_t lhs, int64_t rhs, bool least) {
                    return least ? std::min(lhs, rhs) : std::max(lhs, rhs);
                };
                levelp->setBounds(outer(levelp->staticLeft(), left, ascending),
                                  outer(levelp->staticRight(), right, !ascending), ascending);
            }
            if (!levelp->elemp) break;
            levelp = levelp->elemp.get();
            if (slice && !levelp->isConstrained()) {
                VType actual;
                if (!assocp->actual || !valueType(*assocp->actual, base, actual)) return false;
                if (actual.elemp) constrainType(assocp->flp, *levelp, *actual.elemp);
            } else if (k + 1 == stepp->args.size() && !takeType(*levelp)) {
                return false;
            }
        }
    }
    return true;
}

//! The value of a generic as Verilog has it, or none after a message
Design::Foreign::Generic Lowering::foreignValue(FileLine* flp, const std::string& name,
                                                const Object& object) const {
    const VType& type = object.type;
    if (object.isInteger()) {  // A number without a width
        V3Number num{flp, 32, static_cast<uint32_t>(object.intValue), false};
        num.isSigned(true);
        return {std::make_shared<AstConst>(flp, num)};
    }
    if (object.kind == Object::REAL) {
        return {std::make_shared<AstConst>(flp, AstConst::RealDouble{}, object.realValue)};
    }
    const V3Number& value = object.valuep->num();
    if (type.isBoolean()) {
        V3Number num{flp, 32, value.isNeqZero() ? 1U : 0U, false};
        num.isSigned(true);
        return {std::make_shared<AstConst>(flp, num)};
    }
    if (type.basep == m_std.stringp) {
        const std::string text = type.isNull() ? "" : stringTextOfConst(object.valuep.get());
        return {std::make_shared<AstConst>(flp, AstConst::VerilogStringLiteral{}, text),
                text.find('\0') != std::string::npos};
    }
    if (type.isNull()) {
        unsupportedError(flp, "value without elements of generic '" + name
                                  + "' for a parameter of a Verilog module");
        return {};
    }
    if (value.isFourState()) {
        unsupportedError(flp, "value of generic '" + name
                                  + "' for a parameter of a Verilog module, as an element of it is"
                                    " neither '0' nor '1'");
        return {};
    }
    V3Number num{flp, type.width, 0};
    num.opAssign(value);
    num.isSigned(type.kind == VType::VECTOR && type.signing.isSigned());
    return {std::make_shared<AstConst>(flp, num)};
}

//! Find the values of the generics of a component that no entity has, and declare them for the
//! types and defaults of its ports
bool Lowering::bindForeignGenerics(const Concurrent& conc,
                                   std::map<std::string, Design::Foreign::Generic>& values) {
    for (const GenericDecl& gen : conc.componentp->generics) {
        VType type;
        const bool known = !gen.isType && !gen.isSubprogram
                           && openType(gen.flp, gen.type.basep, type)
                           && ((type.isInt() && !type.isPhysical()) || type.kind == VType::REAL
                               || type.kind == VType::LOGIC || type.kind == VType::BIT
                               || (type.kind == VType::VECTOR && !type.isCharacter())
                               || type.basep == m_std.stringp);
        if (!known) {
            const std::string what = gen.isType ? "generic type"
                                     : gen.isSubprogram
                                         ? "generic subprogram"
                                         : "generic of type '" + gen.type.mark + "'";
            unsupportedError(gen.flp, what + " of component '" + conc.componentp->spelling
                                          + "', which has no entity; the parameters of a Verilog"
                                            " module are integers, real, boolean, std_logic, bit,"
                                            " vectors of these, or string");
            return false;
        }
        for (const DeclaredName& name : gen.names) {
            const auto& assocs = conc.genericAssociations;
            const auto it
                = std::find_if(assocs.begin(), assocs.end(), [&](const PortAssoc& assoc) {
                      return assoc.formal == name.first && assoc.actual;
                  });
            const Expr* const exprp = it == assocs.end() ? gen.init.get() : it->actual.get();
            if (!exprp) {
                conc.flp->v3error("VHDL: generic '" + name.second
                                  + "' has no default value and is not associated.");
                return false;
            }
            m_objects.erase(name.declp);  // Of another instance
            emitConstant({name}, gen.type, exprp, exprp->flp, false, nullptr, "generic actual");
            const Object* const objectp = findObject(name.declp);
            if (!objectp) return false;
            const auto value = foreignValue(exprp->flp, name.second, *objectp);
            if (!value.valuep) return false;
            values[name.first] = value;
        }
    }
    return true;
}

//! A module with the ports of a component that no entity has. It stands for the Verilog module of
//! that name until the design is lowered.
AstModule* Lowering::newForeignModule(const Concurrent& conc) {
    const ComponentDecl& component = *conc.componentp;
    std::map<std::string, Design::Foreign::Generic> generics;
    if (!bindForeignGenerics(conc, generics)) return nullptr;
    AstModule* const modp = new AstModule{
        component.flp,
        encodedName(component.name) + "__Vforeign" + std::to_string(++m_designp->specSeq), "work"};
    m_rootp->addModulesp(modp);
    int pinNum = 0;
    for (const PortDecl& port : component.ports) {
        VType type;
        const auto refuse = [&](const std::string& what) {
            unsupportedError(port.flp, what + " of component '" + component.spelling
                                           + "', which has no entity; the ports of a Verilog"
                                             " module are integers, real, boolean, std_logic, bit,"
                                             " or vectors of these");
            return nullptr;
        };
        if (port.isView) return refuse("view port");
        const std::string typeName = "port of type '" + port.type.mark + "'";
        if (leavesRangeOpen(port.type)) return refuse(typeName + " without a range");
        if (!resolveType(port.type, type)) return nullptr;
        if (!type.isInVerilog()) {
            return refuse(typeName + (type.isNull() ? " without elements" : ""));
        }
        if (port.dir == PortMode::INOUT && type.kind == VType::REAL) {
            return refuse("inout " + typeName);  // As for an entity
        }
        const VDirection direction = port.dir == PortMode::INPUT    ? VDirection::INPUT
                                     : port.dir == PortMode::OUTPUT ? VDirection::OUTPUT
                                                                    : VDirection::INOUT;
        for (const DeclaredName& name : port.names) {
            AstVar* const varp = new AstVar{
                port.flp, port.dir == PortMode::INOUT ? VVarType::WIRE : VVarType::PORT,
                name.first, type.dtp};
            varp->direction(direction);
            varp->declDirection(direction);
            varp->declTyped(true);
            modp->addStmtsp(new AstPort{port.flp, ++pinNum, name.first});
            varp->pinNum(pinNum);
            modp->addStmtsp(varp);
            m_designp->signalTypes[varp] = std::make_shared<VType>(type);
        }
    }
    // A configuration may bind the component to another name
    const std::string& name
        = conc.instanceName == component.name ? component.spelling : conc.instanceName;
    m_designp->foreigns.emplace(modp->name(),
                                Design::Foreign{modp, name, &component, conc.instanceLabel,
                                                conc.flp, std::move(generics)});
    return modp;
}

//! Find the instantiated entity and check the instance's generic map against its interface
bool Lowering::lookupInstanceModule(const Concurrent& conc, AstModule*& modp,
                                    const EntityUnit*& entityp) {
    FileLine* const flp = conc.flp;
    freeInstanceBindings();
    if (!m_modulesp) {
        unsupportedError(flp, "instantiation without an elaborated design");
        return false;
    }
    if (conc.instanceName.empty()) return false;  // Naming it failed and was reported
    const auto modIt = m_modulesp->find(conc.instanceName);
    if (modIt == m_modulesp->end() && conc.componentp && !conc.entityInstantiation) {
        modp = newForeignModule(conc);
        return modp;
    }
    if (modIt == m_modulesp->end()) {
        flp->v3fatalSrc("Entity '" + conc.instanceName + "' was bound, but has no module");
    }
    modp = modIt->second;
    if (!conc.entityInstantiation && !conc.entityChosen) {
        m_designp->componentUses.push_back({m_modp, flp, conc.instanceName});
    }
    if (m_designp) {
        const auto entityIt = m_designp->entities.find(conc.instanceName);
        if (entityIt != m_designp->entities.end()) entityp = entityIt->second;
    }
    if (!conc.genericAssociations.empty() && (!entityp || entityp->generics.empty())) {
        flp->v3error("VHDL: generic map on instance '" + conc.instanceLabel + "' of '"
                     + conc.instanceName + "', which has no generics.");
        return false;
    }
    return true;
}

//! A component declaration's interface must conform to the entity the instance binds,
//! and the association formals are the component's (IEEE 1076-2008 7.3.3)
bool Lowering::checkComponentConformance(const Concurrent& conc, const EntityUnit& entity) {
    if (!conc.componentp) return true;
    const ComponentDecl& component = *conc.componentp;
    const auto sameBase = [](const TypeSpec& lhs, const TypeSpec& rhs) {
        if (!lhs.basep || !rhs.basep || lhs.basep == rhs.basep) return true;
        // Each declares its own generic types
        return lhs.basep->kind == TypeDef::GENERIC && rhs.basep->kind == TypeDef::GENERIC
               && lhs.basep->name == rhs.basep->name;
    };
    bool ok = true;
    std::set<std::string> componentPorts;
    for (const PortDecl& port : component.ports) {
        for (const auto& name : port.names) {
            componentPorts.insert(name.first);
            const PortDecl* entityPortp = nullptr;
            for (const PortDecl& entityPort : entity.ports) {
                for (const auto& entityName : entityPort.names) {
                    if (entityName.first == name.first) entityPortp = &entityPort;
                }
            }
            if (!entityPortp) {
                port.flp->v3error("VHDL: component '" + component.spelling + "' declares port '"
                                  + name.second + "', which entity '" + entity.spelling
                                  + "' does not have.");
                ok = false;
                continue;
            }
            if (entityPortp->dir != port.dir) {
                port.flp->v3error("VHDL: port '" + name.second + "' of component '"
                                  + component.spelling + "' has a different mode from entity '"
                                  + entity.spelling + "'.");
                ok = false;
            }
            if (!sameBase(entityPortp->type, port.type)) {
                port.flp->v3error("VHDL: port '" + name.second + "' of component '"
                                  + component.spelling + "' has a different type from entity '"
                                  + entity.spelling + "'.");
                ok = false;
            }
        }
    }
    for (const PortDecl& port : entity.ports) {
        for (const auto& name : port.names) {
            // The default binding leaves the entity's other ports unassociated, which only
            // an input without a default value makes an error (IEEE 1076-2008 6.5.6.3)
            if (componentPorts.count(name.first) || port.dir != PortMode::INPUT || port.init) {
                continue;
            }
            port.flp->v3error("VHDL: entity '" + entity.spelling + "' has port '" + name.second
                              + "', which component '" + component.spelling
                              + "' does not declare.");
            ok = false;
        }
    }
    std::map<std::string, const GenericDecl*> componentGenerics;
    for (const GenericDecl& generic : component.generics) {
        for (const auto& name : generic.names) componentGenerics[name.first] = &generic;
    }
    for (const auto& entry : componentGenerics) {
        const GenericDecl* entityGenericp = nullptr;
        for (const GenericDecl& generic : entity.generics) {
            for (const auto& name : generic.names) {
                if (name.first == entry.first) entityGenericp = &generic;
            }
        }
        if (!entityGenericp) {
            entry.second->flp->v3error("VHDL: component '" + component.spelling
                                       + "' declares generic '" + entry.first + "', which entity '"
                                       + entity.spelling + "' does not have.");
            ok = false;
            continue;
        }
        const bool sameKind = entry.second->isType == entityGenericp->isType
                              && entry.second->isSubprogram == entityGenericp->isSubprogram;
        if (!sameKind
            || (!entry.second->isType && !entry.second->isSubprogram
                && !sameBase(entry.second->type, entityGenericp->type))) {
            entry.second->flp->v3error("VHDL: generic '" + entry.first + "' of component '"
                                       + component.spelling + "' does not conform to entity '"
                                       + entity.spelling + "'.");
            ok = false;
        }
    }
    for (const GenericDecl& generic : entity.generics) {
        for (const auto& entry : generic.names) {
            // A generic the component omits takes its default value, or that of a configuration
            if (componentGenerics.count(entry.first) || generic.init) continue;
            const auto names = [&](const PortAssoc& assoc) { return assoc.formal == entry.first; };
            if (std::any_of(conc.genericAssociations.begin(), conc.genericAssociations.end(),
                            names)) {
                continue;
            }
            entity.flp->v3error("VHDL: entity '" + entity.spelling + "' has generic '"
                                + entry.first + "', which component '" + component.spelling
                                + "' does not declare.");
            ok = false;
        }
    }
    return ok;
}

//! Select the pre-lowered module when an instance names a non-default architecture
bool Lowering::selectInstanceArchitecture(const Concurrent& conc, const EntityUnit* entityp,
                                          AstModule*& modp) {
    FileLine* const flp = conc.flp;
    if (!conc.architectureName.empty()) {
        const bool known
            = entityp && m_designp && m_designp->archsByName.count(conc.instanceName)
              && m_designp->archsByName.at(conc.instanceName).count(conc.architectureName);
        if (!known) {
            flp->v3error("VHDL: entity '" + conc.instanceName + "' has no architecture '"
                         + conc.architectureName + "'.");
            return false;
        }
        // A specialized module selects its architecture itself; the base module's is the
        // default, so only a different one needs the pre-lowered module
        if (!entityNeedsSpecialization(*entityp, *m_designp)) {
            const auto defaultIt = m_designp->archs.find(conc.instanceName);
            const bool isDefault = defaultIt != m_designp->archs.end()
                                   && defaultIt->second->name == conc.architectureName;
            if (!isDefault) {
                const auto moduleIt
                    = m_designp->archModules.find({conc.instanceName, conc.architectureName});
                // createSelectedArchModules lowered one for every such selection
                UASSERT(moduleIt != m_designp->archModules.end(),
                        "No module lowered for a selected architecture");
                modp = moduleIt->second;
            }
        }
    }
    return true;
}

//! Derive unconstrained port ranges at this instance and specialize the module
bool Lowering::specializeInstancePorts(const Concurrent& conc, const EntityUnit* entityp,
                                       AstModule*& modp, PortBoundsMap& portBounds) {
    // An entity reached only through its own recursion, under a generate condition, is
    // still a top
    if (entityp && !m_designp->recursiveEdges.count({m_entityName, conc.instanceName})) {
        m_designp->instantiated.insert(conc.instanceName);
    }
    if (entityp) {
        for (const PortDecl& port : entityp->ports) {
            if (port.isView || !leavesRangeOpen(port.type)) continue;
            const auto typep = std::make_shared<VType>();
            if (!derivePortType(*entityp, conc, port, *typep)) return false;
            for (const auto& name : port.names) portBounds[name.first] = typep;
        }
        if (!entityp->generics.empty() || !portBounds.empty()) {
            modp = specializeInstance(conc, *entityp, modp, portBounds);
            if (!modp) return false;
        } else {
            m_designp->baseUsed.insert(entityp->name);
        }
    }
    return true;
}

//! The ports of a module in pin order
std::vector<AstVar*> Lowering::instancePorts(const AstModule* modp) {
    std::vector<AstVar*> ports;
    for (AstNode* const itemp : modp->stmtspList()) {
        AstVar* const varp = VN_CAST(itemp, Var);
        if (varp && varp->isIO()) ports.push_back(varp);
    }
    std::sort(ports.begin(), ports.end(),
              [](const AstVar* lp, const AstVar* rp) { return lp->pinNum() < rp->pinNum(); });
    return ports;
}

const VField* Lowering::findRecordField(const VType& rec, const std::string& member) {
    const int position = rec.indexOf(member);
    return position < 0 ? nullptr : &rec.fields[static_cast<std::size_t>(position)];
}

//! An unassociated or `open` input takes its declared default; anything else
//! stays unconnected (IEEE 1076-2008 6.5.7.1)
AstNodeExpr* Lowering::instanceDeclaredDefault(const Concurrent& conc, const EntityUnit* entityp,
                                               const AstVar* portp, const VType& aggType,
                                               const VType& portType, bool& defaultError) {
    FileLine* const flp = conc.flp;
    if (!entityp || !portp->direction().isInput()) return nullptr;
    for (const PortDecl& port : entityp->ports) {
        if (!port.init) continue;
        const bool matches = std::any_of(port.names.begin(), port.names.end(),
                                         [&](const std::pair<std::string, std::string>& name) {
                                             return name.first == portp->name();
                                         });
        if (!matches) continue;
        // The generics have the values that this instance binds
        bool conforms = false;
        AstNodeExpr* defaultp = nullptr;
        {
            const ScopeGuard guard{*this};
            restoreScope(ScopeSave{});
            registerGenerics(entityp->generics, &m_instanceBindings, true);
            conforms = lengthConforms(aggType, *port.init, "port default");
            if (conforms) defaultp = lowerExpr(*port.init, &aggType);
        }
        if (!conforms || !defaultp) {
            defaultError = true;
            return nullptr;
        }
        if (valueWidth(defaultp) != aggType.width) {
            port.flp->v3error("VHDL: default of port " + portp->prettyNameQ()
                              + " does not have the port's length (IEEE 1076-2008 14.3.5).");
            defaultp->deleteTree();
            defaultError = true;
            return nullptr;
        }
        return resizeExpr(defaultp, portType, flp);
    }
    return nullptr;
}

//! Whether an expression is written as the name of an object or of a part of one. Attributes
//! such as 'delayed are signals too (IEEE 1076-2008 16.2.4).
bool Lowering::isObjectName(const Expr& expr) {
    const Expr* exprp = &expr;
    while (exprp->a
           && (exprp->kind == Expr::PAREN || exprp->kind == Expr::INDEX
               || exprp->kind == Expr::SLICE || exprp->kind == Expr::SELECTED)) {
        exprp = exprp->a.get();
    }
    return exprp->kind == Expr::EXTERNAL
           || (exprp->kind == Expr::ATTR && isSignalAttribute(exprp->text)) || isObject(*exprp);
}

//! Whether an actual is a conversion function or a type conversion with a name as its only
//! operand, which belongs to the association (IEEE 1076-2008 6.5.7.1)
bool Lowering::isConvertedName(const Expr& actual) {
    const Expr* exprp = &actual;
    while (exprp->kind == Expr::PAREN && exprp->a) exprp = exprp->a.get();
    return exprp->kind == Expr::CONVERSION ? isObjectName(*exprp->a)
                                           : exprp->kind == Expr::CALL && exprp->args.size() == 1
                                                 && isObjectName(*exprp->args[0]);
}

//! Whether an expression is an object, or elements of one that are known at elaboration
static bool isElement(AstNodeExpr* exprp) {
    AstVarRef* const refp = VN_CAST(exprp->baseFromp(true), VarRef);
    int lsb = 0;
    int width = 0;
    return refp && selectedBits(refp, lsb, width);
}

//! Lower the actual of an input. An expression that is no name of a signal is one with a signal
//! of its own, which a concurrent assignment gives the value (IEEE 1076-2008 6.5.6.3).
AstNodeExpr* Lowering::lowerInput(const Expr& actual, const VType& type) {
    Activation activation;
    activation.flp = actual.flp;
    activation.concurrent = true;
    VL_RESTORER(m_eventTestsp);
    const StatementSink sink{*this};
    m_eventTestsp = &activation.tests;
    // The lowered form cannot tell, as a name may be all that is left of an expression
    const bool converted = isConvertedName(actual);
    const bool named = converted || isObjectName(actual);
    AstNodeExpr* const valuep = lowerExpr(actual, &type);
    AstNodeStmt* const pendingp = takePendingStmts();
    const auto isConstant = [&]() {
        return valuep->forall([](const AstNode* nodep) {
            const AstVarRef* const refp = VN_CAST(nodep, VarRef);
            return refp ? refp->varp()->isParam() : !VN_IS(nodep, Dot) && !VN_IS(nodep, ParseRef);
        });
    };
    if (!valuep || (onlyChecks(pendingp) && ((named && isElement(valuep)) || isConstant()))) {
        if (pendingp) pendingp->deleteTree();
        activation.deleteTree();
        return valuep;
    }
    addWaitSignals(actual, activation.signalps);
    AstVar* const signalp
        = newInternalVar(actual.flp, "__Vact_" + std::to_string(++m_loopSeq), valuep->dtypep());
    m_modp->addStmtsp(signalp);
    AstVarRef* const lhsp = new AstVarRef{actual.flp, signalp, VAccess::WRITE};
    if (activation.tests.empty()) {
        emitWire(actual.flp,
                 AstNode::addNextNull<AstNodeStmt, AstNodeStmt>(
                     pendingp, new AstAssignW{actual.flp, lhsp, valuep}),
                 activation.signalps, converted);
    } else {
        activation.bodyp = AstNode::addNextNull<AstNodeStmt, AstNodeStmt>(
            pendingp, new AstAssignDly{actual.flp, lhsp, valuep});
        emitActivation(activation);
    }
    return new AstVarRef{actual.flp, signalp, VAccess::READ};
}

//! Bind a whole port to one actual, or take its declared default for `open`
bool Lowering::bindWholePort(InstancePortBind& ctx, AstVar* portp, const PortAssoc& assoc,
                             const VType& aggType, const VType& portType, AstNodeExpr*& actualp) {
    FileLine* const flp = ctx.conc.flp;
    // The whole port connects to one actual; an `open` association leaves
    // it unconnected, so an input takes its declared default
    if (assoc.actual) {
        // IEEE 1076-2008 6.5.7.1: the actual must conform to the formal's
        // type. A scalar of another base type is a user error, not a resize.
        if (!lengthConforms(aggType, *assoc.actual, "port actual")) return false;
        const bool driven = portp->direction().isOutput() || portp->direction().isInout();
        AstNodeExpr* valuep
            = driven ? lowerDesignator(*assoc.actual, true) : lowerInput(*assoc.actual, aggType);
        if (!valuep) return false;
        if (valueWidth(valuep) != aggType.width) {
            assoc.flp->v3error("VHDL: actual of port " + portp->prettyNameQ()
                               + " does not have the port's length "
                                 "(IEEE 1076-2008 14.3.5).");
            valuep->deleteTree();
            return false;
        }
        if (driven && portType.isNull()) {
            valuep->deleteTree();  // No bits to drive, so no net to connect
            return true;
        }
        if (driven && VN_IS(valuep, BitsToRealD)) {
            // The bits of an element are no real net, so another one is between
            AstVar* const tempp
                = newInternalVar(flp, "__Vconv_" + std::to_string(++m_loopSeq), portp->dtypep());
            m_modp->addStmtsp(tempp);
            AstNodeStmt* const assignp
                = new AstAssignW{flp, valuep, new AstVarRef{flp, tempp, VAccess::READ}};
            emitAssociation(flp, assignp);
            valuep = new AstVarRef{flp, tempp, VAccess::WRITE};
        }
        actualp = resizeExpr(valuep, portType, flp);
    } else {
        actualp = instanceDeclaredDefault(ctx.conc, ctx.entityp, portp, aggType, portType,
                                          ctx.defaultError);
        if (!actualp && !ctx.defaultError && portp->direction().isInput()) {
            assoc.flp->v3error("VHDL: input port " + portp->prettyNameQ()
                               + " is left open and has no default value.");
            return false;
        }
    }
    return true;
}

//! An output converted on the formal side drives a temporary of the port's type, and a
//! concurrent assignment converts it onto the actual (IEEE 1076-2008 6.5.7.1)
bool Lowering::bindConvertedPort(InstancePortBind& ctx, AstVar* portp, const PortAssoc& assoc,
                                 const VType& portType, AstNodeExpr*& actualp) {
    if (portp->direction().isInput()) {
        assoc.flp->v3error("VHDL: conversion on the formal side of input port "
                           + portp->prettyNameQ() + " (IEEE 1076-2008 6.5.7.1).");
        return false;
    }
    if (portp->direction().isInout()) {
        unsupportedError(assoc.flp, "conversion on the formal side of an inout port");
        return false;
    }
    if (!assoc.actual) return true;
    const auto declaredIt = m_designp->signalTypes.find(portp);
    const std::string name = "__Vconv_" + std::to_string(++m_loopSeq);
    AstVar* const tempp = new AstVar{assoc.flp, VVarType::VAR, name, portp->dtypep()};
    m_modp->addStmtsp(tempp);
    auto assignp = std::make_unique<Concurrent>(Concurrent::ASSIGN);
    assignp->flp = assoc.flp;
    assignp->association = true;
    assignp->target = cloneExpr(*assoc.actual);
    assignp->value = cloneExpr(*assoc.conversion);
    Expr& value = *assignp->value;
    Expr& operand = value.kind == Expr::CALL ? *value.args[0] : *value.a;
    operand.text = name;
    operand.spelling = name;
    m_ownDecls.emplace_back(NameClass::SIGNAL, name);
    operand.declp = &m_ownDecls.back();
    const VType& type
        = declaredIt != m_designp->signalTypes.end() ? *declaredIt->second : portType;
    ctx.conversions.emplace_back(std::move(assignp), Object{tempp, type});
    actualp = new AstVarRef{assoc.flp, tempp, VAccess::WRITE};
    return true;
}

//! The part of a port that a formal such as `p(1).f(3 downto 0)` names: its type, and its
//! offset from the least significant bit
bool Lowering::resolveFormalPart(const AstVar* portp, const PortAssoc& assoc, const Expr& part,
                                 const VType& portType, VType& type, int& lsb) {
    if (part.kind == Expr::NAME) {
        type = portType;
        lsb = 0;
        return true;
    }
    if (!resolveFormalPart(portp, assoc, *part.a, portType, type, lsb)) return false;
    if (part.kind == Expr::SELECTED) {
        const VField* const fieldp = findRecordField(type, part.text);
        UASSERT_OBJ(fieldp, portp, "Name of an element that the port does not have");
        lsb += fieldp->offset;
        const VTypeP fieldTypep = fieldp->type;
        type = *fieldTypep;
        return true;
    }
    const bool slice = part.kind == Expr::SLICE;
    for (size_t k = 0; k < (slice ? 1 : part.args.size()); ++k) {
        int64_t left = 0;
        int64_t right = 0;
        UASSERT_OBJ(type.isVector() && (slice || part.kind == Expr::INDEX), portp,
                    "Index of an element of a port that is not an array");
        if (slice ? !staticIndexesFold(part.b, part.c, left, right)
                  : !staticIntFold(part.args[k], left)) {
            unsupportedError(assoc.flp, "non-static port association range");
            return false;
        }
        const bool ascending = part.text == "to";
        VType elem = elementType(type, assoc.flp);
        elem.width = type.elemWidth;
        if (!slice) {
            right = left;
        } else {
            elem = type;
            elem.setBounds(left, right, ascending);
            elem.setArrayWidth();
            elem.dtp = findVectorWidth(assoc.flp, elem.kwd, elem.signing, elem.width);
        }
        const int offsetLeft = type.indexOffset(VBound{left});
        const int offsetRight = type.indexOffset(VBound{right});
        const int low = std::min(offsetLeft, offsetRight);
        const bool null = slice && !elem.length();
        if (!null && (low < 0 || std::max(offsetLeft, offsetRight) >= type.length())) {
            assoc.flp->v3error("VHDL: association is out of range of port " + portp->prettyNameQ()
                               + ".");
            return false;
        }
        if (!null) lsb += low * type.elemWidth;
        type = elem;
    }
    return true;
}

//! Bind a port whose parts are associated individually
bool Lowering::bindPartialPort(InstancePortBind& ctx, AstVar* portp,
                               const std::vector<const PortAssoc*>& assocs, const VType& portType,
                               AstNodeExpr*& actualp) {
    FileLine* const flp = ctx.conc.flp;
    struct Connection final {
        int lsb = 0;  // Least significant bit of the connected part
        VType type;  // Type of the connected part
        const PortAssoc* assocp = nullptr;  // The association that connects it
    };
    std::vector<Connection> connections;
    for (const PortAssoc* const assocp : assocs) {
        Connection connection;
        connection.assocp = assocp;
        if (!resolveFormalPart(portp, *assocp, *assocp->formalPart, portType, connection.type,
                               connection.lsb)) {
            return false;
        }
        if (assocp->conversion) {
            if (!keepsBits(*assocp->conversion)) {
                unsupportedError(assocp->flp, "conversion of a part of a formal");
                return false;
            }
            VType converted = unconstrainedVectorType(assocp->conversion->declp);
            constrainType(assocp->flp, converted, connection.type);
            connection.type = converted;
        }
        if (connection.type.width) connections.push_back(std::move(connection));
    }
    // From the most significant part down
    std::sort(connections.begin(), connections.end(),
              [](const Connection& lhs, const Connection& rhs) { return lhs.lsb > rhs.lsb; });
    int next = portType.width;
    for (const Connection& connection : connections) {
        if (connection.lsb + connection.type.width > next) {
            connection.assocp->flp->v3error("VHDL: part of port " + portp->prettyNameQ()
                                            + " is associated more than once "
                                              "(IEEE 1076-2008 6.5.7.1).");
            return false;
        }
        if (portp->direction().isInput() && connection.lsb + connection.type.width < next) break;
        next = connection.lsb;
    }
    if (portp->direction().isInput() && next) {
        flp->v3error("VHDL: part of input port " + portp->prettyNameQ()
                     + " is not associated (IEEE 1076-2008 6.5.7.1).");
        return false;
    }
    const bool drives = !portp->direction().isInput();
    AstVar* tempVarp = nullptr;
    if (portp->direction().isOutput()) {
        // Each actual is driven from its part of a temporary that the instance writes
        tempVarp = new AstVar{flp, VVarType::VAR,
                              "__Vind_" + std::to_string(++m_loopSeq) + "__" + portp->name(),
                              portp->dtypep()};
        m_modp->addStmtsp(tempVarp);
    }
    AstNodeStmt* headp = nullptr;
    const auto fail = [&]() {
        if (headp) headp->deleteTree();
        if (actualp) VL_DO_CLEAR(actualp->deleteTree(), actualp = nullptr);
        return false;
    };
    for (const Connection& connection : connections) {
        const PortAssoc& assoc = *connection.assocp;
        const VType& type = connection.type;
        AstNodeExpr* valuep = nullptr;
        if (assoc.actual) {
            valuep
                = drives ? lowerDesignator(*assoc.actual, true) : lowerInput(*assoc.actual, type);
            if (!valuep) return fail();
            if (valueWidth(valuep) != type.width) {
                assoc.flp->v3error("VHDL: actual of a part of port " + portp->prettyNameQ()
                                   + " does not have the part's length (IEEE 1076-2008 14.3.5).");
                valuep->deleteTree();
                return fail();
            }
            valuep = resizeExpr(valuep, type, flp);
        } else if (tempVarp) {
            continue;
        } else if (drives) {
            // Nothing else is connected to the open part of an inout
            AstVar* const openp = new AstVar{
                flp, VVarType::WIRE,
                "__Vopen_" + std::to_string(++m_loopSeq) + "__" + portp->name(), type.dtp};
            m_modp->addStmtsp(openp);
            valuep = new AstVarRef{flp, openp, VAccess::WRITE};
        } else if (assoc.partDefault) {
            AstNodeExpr* const defp = lowerValue(*assoc.partDefault, portType, "port default");
            if (!defp) return fail();
            valuep = new AstSel{flp, defp, connection.lsb, type.width};
        } else if (AstNodeExpr* const defp = instanceDeclaredDefault(
                       ctx.conc, ctx.entityp, portp, portType, portType, ctx.defaultError)) {
            // An open input element keeps the port's default, unknown without one
            valuep = new AstSel{flp, defp, connection.lsb, type.width};
        } else if (ctx.defaultError) {
            return fail();
        } else if (portType.kind == VType::RECORD) {
            unsupportedError(assoc.flp, "open record-member port association");
            return fail();
        } else {
            valuep = makeRepeatedConst(
                flp, vectorType(flp, portType.kwd, VSigning::NOSIGN, type.width), 'x');
        }
        if (tempVarp) {
            AstNodeExpr* const partp
                = packedElementValue(flp,
                                     new AstSel{flp, new AstVarRef{flp, tempVarp, VAccess::READ},
                                                connection.lsb, type.width},
                                     type);
            headp = AstNode::addNext<AstNodeStmt, AstNodeStmt>(headp,
                                                               new AstAssign{flp, valuep, partp});
        } else {
            if (valuep->isDouble()) valuep = new AstRealToBits{flp, valuep};
            actualp = actualp ? new AstConcat{flp, actualp, valuep} : valuep;
        }
    }
    if (tempVarp) {
        if (headp) emitAssociation(flp, headp);
        actualp = new AstVarRef{flp, tempVarp, VAccess::WRITE};
    }
    if (actualp) actualp->dtypep(portp->dtypep());
    return true;
}

//! Bind one port's associations and append the resulting pin
bool Lowering::bindInstancePort(InstancePortBind& ctx, AstVar* portp, AstPin*& pinsp) {
    const Concurrent& conc = ctx.conc;
    FileLine* const flp = conc.flp;
    std::vector<const PortAssoc*> assocs;
    for (const PortAssoc& assoc : instanceAssocs(conc)) {
        if (assoc.formal == portp->name()) assocs.push_back(&assoc);
    }
    // The data type of a port is a flat vector, so its actual conforms to the declared type, with
    // the index ranges this instance fixed. The port of a view element only has a data type.
    VType portType;
    if (!enumTypeOfDType(portp->dtypep(), portType)) portType = typeOfDType(portp->dtypep());
    const auto declaredIt = m_designp->signalTypes.find(portp);
    const VType& declaredType
        = declaredIt != m_designp->signalTypes.end() ? *declaredIt->second : portType;
    AstNodeExpr* actualp = nullptr;
    if (assocs.empty()) {
        actualp = instanceDeclaredDefault(conc, ctx.entityp, portp, declaredType, portType,
                                          ctx.defaultError);
        if (!actualp && !ctx.defaultError && portp->direction().isInput()) {
            flp->v3error("VHDL: input port " + portp->prettyNameQ()
                         + " has no default value and is not associated.");
            return false;
        }
    } else {
        if (assocs.front()->formalPart) {
            if (!bindPartialPort(ctx, portp, assocs, declaredType, actualp)) return false;
        } else if (assocs.front()->conversion
                   && (!keepsBits(*assocs.front()->conversion)
                       || portp->direction() == VDirection::OUTPUT)) {
            if (!bindConvertedPort(ctx, portp, *assocs.front(), portType, actualp)) return false;
        } else if (!bindWholePort(ctx, portp, *assocs.front(), declaredType, portType, actualp)) {
            return false;
        }
    }
    AstPin* const pinp = new AstPin{flp, portp->pinNum(), portp->name(), actualp};
    pinp->modVarp(portp);
    pinsp = pinsp ? AstNode::addNext<AstPin, AstPin>(pinsp, pinp) : pinp;
    return true;
}

//! An instantiation becomes an AstCell bound to the instantiated entity's module
AstNode* Lowering::lowerInstance(const Concurrent& conc) {
    FileLine* const flp = conc.flp;
    AstModule* modp = nullptr;
    const EntityUnit* entityp = nullptr;
    if (!lookupInstanceModule(conc, modp, entityp)) return nullptr;
    mapComponentAssocs(conc);
    if (!expandViewAssocs(conc, entityp)) return nullptr;
    // A component declaration's interface must conform to the entity the instance binds
    if (!conc.entityInstantiation && entityp && !checkComponentConformance(conc, *entityp)) {
        return nullptr;
    }
    if (!selectInstanceArchitecture(conc, entityp, modp)) return nullptr;
    PortBoundsMap portBounds;
    if (!specializeInstancePorts(conc, entityp, modp, portBounds)) return nullptr;
    const std::vector<AstVar*> ports = instancePorts(modp);
    InstancePortBind ctx{conc, entityp, false, {}};
    AstPin* pinsp = nullptr;
    for (AstVar* const portp : ports) {
        if (!bindInstancePort(ctx, portp, pinsp)) {
            if (pinsp) pinsp->deleteTree();
            return nullptr;
        }
    }
    // The names that a component declares are not those of the entity
    for (const PortAssoc& assoc : instanceAssocs(conc)) {
        const bool known = std::any_of(ports.begin(), ports.end(), [&](const AstVar* portp) {
            return portp->name() == assoc.formal;
        });
        // An entity without an architecture, itself reported, got no ports
        if (!known && m_designp->archs.count(conc.instanceName)) {
            flp->v3error("VHDL: entity '" + conc.instanceName + "' has no port '"
                         + assoc.formalSpelling + "'.");
        }
    }
    for (const auto& conversion : ctx.conversions) {
        const ScopeGuard guard{*this};
        const Expr& value = *conversion.first->value;
        const Expr& operand = value.kind == Expr::CALL ? *value.args[0] : *value.a;
        declareObject(operand.declp, Object{conversion.second});
        emitConcurrentAssign(*conversion.first);
    }
    // Blocks are flattened into the module, so two of them may repeat a label
    std::string cellName = conc.instanceLabel + m_genSuffix;
    // A block's label may also be that of a signal outside it
    if (!m_memberNames.insert(cellName).second) {
        cellName += "__blk" + std::to_string(++m_genSeq);
    }
    AstCell* const cellp = new AstCell{flp, flp, cellName, modp->name(), pinsp, nullptr, nullptr};
    freeInstanceBindings();
    return cellp;
}

//! Declare what a block or generate declares
void Lowering::emitLocalDecls(LocalPart& part, const LocalDecls& items, const char* prefix) {
    registerSubprograms(items.subprograms, -1, part.index());
    part.declared();
    const auto emitDecl = [&](const Decl& decl) {
        if (decl.kind == Decl::CONSTANT) {
            emitModuleConstant(decl, prefix);
            return;
        }
        VType type;
        if (!resolveType(decl.type, type)) return;
        if (rejectUnmodelledObject(type, decl.flp)) return;
        for (const DeclaredName& name : decl.names) {
            const std::string mangled
                = std::string{prefix} + std::to_string(++m_loopSeq) + "__" + name.first;
            AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, mangled, type.dtp};
            traceDeclared(varp);
            m_modp->addStmtsp(varp);
            declareObject(name.declp, Object{varp, type});
            if (decl.kind == Decl::VARIABLE) addSharedVariable(varp);
            emitInitialValue(m_modp, varp, type, decl.init.get());
        }
    };
    elaborateInOrder(items, emitDecl, [&part]() { part.declared(); });
}

//! The first association of a generic or a port of a block
static const PortAssoc* blockAssocFor(const std::vector<PortAssoc>& assocs,
                                      const std::string& folded) {
    const auto it = std::find_if(assocs.begin(), assocs.end(),
                                 [&](const PortAssoc& assoc) { return assoc.formal == folded; });
    return it == assocs.end() ? nullptr : &*it;
}

bool Lowering::bindBlockGenericActuals(const Concurrent& conc, GenericValues& values) {
    for (const GenericDecl& gen : conc.generics) {
        if (gen.isType || gen.isSubprogram) {
            unsupportedError(gen.flp, "block generic that is a type or subprogram");
            return false;
        }
        VType declared;
        if (!resolveType(gen.type, declared) || !declared.isInt()) {
            unsupportedError(gen.flp, "block generic that is not an integer");
            return false;
        }
        for (const auto& name : gen.names) {
            const PortAssoc* const assocp = blockAssocFor(conc.genericAssociations, name.first);
            if (!assocp || !assocp->actual) continue;
            int64_t value = 0;
            if (!staticIntFold(assocp->actual, value)) {
                // Lowering reports a name that is not declared, and returns nothing for it
                if (AstNodeExpr* const lowp = lowerExpr(*assocp->actual, &declared)) {
                    lowp->deleteTree();
                    unsupportedError(assocp->flp, "block generic actual that is not static");
                }
                return false;
            }
            values[name.declp] = value;
        }
    }
    return true;
}

bool Lowering::declareBlockGenerics(const Concurrent& conc, const GenericValues& values) {
    for (const GenericDecl& gen : conc.generics) {
        VType declared;
        resolveType(gen.type, declared);  // Known to be an integer type
        for (const auto& name : gen.names) {
            int64_t value = 0;
            const auto valueIt = values.find(name.declp);
            if (valueIt != values.end()) {
                value = valueIt->second;
            } else if (!gen.init) {
                gen.flp->v3error("VHDL: generic '" + name.second
                                 + "' of block has no default value and no association.");
                return false;
            } else if (!staticIntFold(gen.init, value)) {
                unsupportedError(gen.flp, "block generic default that is not static");
                return false;
            }
            declareInteger(name.declp, value, &declared);
        }
    }
    return true;
}

//! A port whose subtype has a written range, or names a constrained subtype, has that index
//! range, so its actual must have the same length and range. An unconstrained port takes the
//! actual's bounds, and is not checked here.
bool Lowering::matchBlockPortRange(const PortDecl& port, const std::string& spelling,
                                   const VType& actual) {
    const VType* const namedp = findType(port.type.declp);
    const bool named = namedp && !namedp->unconstrainedBase;
    if (!port.type.hasRange && !named) return true;
    VType portType;
    if (!resolveType(port.type, portType)) return false;
    if (portType.kind != VType::VECTOR && portType.kind != VType::ARRAY) return true;
    if (portType.length() != actual.length()) {
        port.flp->v3error("VHDL: block port '" + spelling
                          + "' does not have the length of its actual.");
        return false;
    }
    if (portType.staticLeft() != actual.staticLeft()
        || portType.staticRight() != actual.staticRight()
        || portType.ascending != actual.ascending) {
        unsupportedError(port.flp, "block port '" + spelling
                                       + "' whose index range differs from its actual");
        return false;
    }
    return true;
}

bool Lowering::bindBlockPorts(const Concurrent& conc) {
    // Every actual is resolved before any port name is declared, since a port may share the
    // name of the signal its actual names
    std::vector<std::pair<const Declaration*, Object>> ports;
    for (const PortDecl& port : conc.ports) {
        if (port.isView) {
            unsupportedError(port.flp, "block view port");
            return false;
        }
        for (const auto& name : port.names) {
            const PortAssoc* const assocp = blockAssocFor(conc.associations, name.first);
            if (!assocp || !assocp->actual) {
                unsupportedError(port.flp, "block port '" + name.second + "' without an actual");
                return false;
            }
            const Expr& actual = *assocp->actual;
            if (actual.kind != Expr::NAME || assocp->formalPart) {
                unsupportedError(assocp->flp, "block port map that is not a whole signal");
                return false;
            }
            const Object* const signalp = findObject(actual);
            if (!signalp || !signalp->isVariable()) {
                unsupportedError(assocp->flp, "block port map actual that is not a signal");
                return false;
            }
            if (!matchBlockPortRange(port, name.second, signalp->type)) return false;
            ports.emplace_back(name.declp, *signalp);
        }
    }
    // The port is the actual itself, so it needs no driver and no delta cycle of its own
    for (const auto& port : ports) declareObject(port.first, Object{port.second});
    return true;
}

void Lowering::emitConcurrent(const Concurrent& conc) {
    const Concurrent& stmt = conc;
    m_checkSites.clear();
    if (stmt.kind == Concurrent::CALL) {
        emitAsProcess(stmt);
        return;
    }
    if (stmt.kind == Concurrent::GEN_FOR) {
        emitGenerateFor(stmt);
        return;
    }
    if (stmt.kind == Concurrent::GEN_IF) {
        // Conditions are evaluated in order; elaboration proceeds in the first
        // branch whose condition is true, or in the else part
        const GenBranch* takenp = nullptr;
        if (stmt.selector) {
            std::vector<const std::vector<ExprP>*> arms;
            for (const GenBranch& branch : stmt.branches) arms.push_back(&branch.choices);
            const int chosen = chosenArm(stmt.flp, *stmt.selector, arms);
            if (chosen < 0) return;
            takenp = &stmt.branches[chosen];
        }
        for (const GenBranch& branch : stmt.branches) {
            if (takenp) break;
            if (!branch.cond) {  // The else part
                takenp = &branch;
                break;
            }
            AstNodeExpr* const condp = lowerCond(*branch.cond);
            AstConst* const foldedp = condp ? foldStatic(condp) : nullptr;
            if (condp) condp->deleteTree();
            if (!foldedp) {
                unsupportedError(stmt.flp, "generate condition that is not static");
                return;
            }
            const bool taken = foldedp->num().isTrue();
            foldedp->deleteTree();
            if (taken) {
                takenp = &branch;
                break;
            }
        }
        if (!takenp) return;  // No condition was true and there is no else part
        LocalPart part{*this};
        VL_RESTORER_COPY(m_checkPlace);
        enterCheckPlace(stmt.labelSpelling);
        const std::string savedSuffix = m_genSuffix;
        m_genSuffix = savedSuffix + "__gen" + std::to_string(++m_genSeq);
        emitLocalDecls(part, *takenp, "__Vgen_");
        for (const auto& bodyConcp : takenp->stmts) {
            if (bodyConcp) emitConcurrent(*bodyConcp);
        }
        m_genSuffix = savedSuffix;
        return;
    }
    if (stmt.kind == Concurrent::BLOCK) {
        // The header's actuals are written in the enclosing scope, so they are evaluated
        // before the block's own names are declared
        GenericValues genericValues;
        if (!bindBlockGenericActuals(stmt, genericValues)) return;
        // A block's declarative items are visible to its statements only
        LocalPart part{*this};
        VL_RESTORER_COPY(m_checkPlace);
        enterCheckPlace(stmt.labelSpelling);
        if (!declareBlockGenerics(stmt, genericValues) || !bindBlockPorts(stmt)) return;
        emitLocalDecls(part, stmt, "__Vblk_");
        ++m_blockDepth;
        for (const auto& bodyConcp : stmt.body) {
            if (bodyConcp) emitConcurrent(*bodyConcp);
        }
        --m_blockDepth;
        return;
    }
    if (stmt.kind == Concurrent::INSTANCE) {
        if (AstNode* const cellp = lowerInstance(stmt)) m_modp->addStmtsp(cellp);
        return;
    }
    if (stmt.kind == Concurrent::PROCESS) {
        lowerProcess(*stmt.process);
        return;
    }
    emitConcurrentAssign(stmt);
}

//! The name of the value at a position, or the position if the type has no names here
static std::string valueName(const VType& type, int64_t position) {
    if (type.isBoolean()) return position ? "true" : "false";
    if (type.isCharacter()) return characterImage(static_cast<int>(position));
    return type.kind == VType::ENUM && position >= 0
                   && position < static_cast<int64_t>(type.literals.size())
               ? type.literals[static_cast<std::size_t>(position)]
               : std::to_string(position);
}

void Lowering::emitGenerateFor(const Concurrent& stmt) {
    // A generate loop is unrolled with its parameter bound as a constant
    VType range;
    int64_t first = 0;
    int64_t last = 0;
    if (!stmt.hi && stmt.lo && namedRange(*stmt.lo, range) && range.hasStaticBounds()) {
        // `for i in <type mark>` or `<name>'range`
    } else if (stmt.hi && loopBounds(stmt.lo, stmt.hi, first, last)) {
        range.setBounds(first, last, stmt.rangeAscending);
    } else {
        unsupportedError(stmt.flp, "generate range that is not static");
        return;
    }
    if (!range.rangeLength()) return;
    const int64_t left = range.staticLeft();
    const int64_t right = range.staticRight();
    const bool up = range.ascending;
    VType paramType;
    const bool enumLoop = loopEnumType(stmt.lo.get(), !stmt.hi, paramType);
    if (std::llabs(right - left) > MAX_FOLD_ITERATIONS) {
        unsupportedError(stmt.flp, "generate range with more than "
                                       + std::to_string(MAX_FOLD_ITERATIONS) + " iterations");
        return;
    }
    for (int64_t value = left;; value += up ? 1 : -1) {
        LocalPart part{*this};
        const std::string savedSuffix = m_genSuffix;
        m_genSuffix = savedSuffix + "__gen" + std::to_string(++m_genSeq);
        VL_RESTORER_COPY(m_checkPlace);
        enterCheckPlace(stmt.labelSpelling + "("
                        + (enumLoop ? valueName(paramType, value) : std::to_string(value)) + ")");
        declareInteger(stmt.loopDeclp, value, enumLoop ? &paramType : nullptr);
        emitLocalDecls(part, stmt, "__Vgen_");
        for (const auto& bodyConcp : stmt.body) {
            if (bodyConcp) emitConcurrent(*bodyConcp);
        }
        m_genSuffix = savedSuffix;
        if (value == right) break;
    }
}

//! The levels of a value that is only 'H' and 'L', else empty: one for all its elements, or
//! one for each from the left
static std::string weakLevels(const Expr& value) {
    if (!Metavalues::canHold(value.basep)) return "";
    if (value.kind == Expr::PAREN || value.kind == Expr::AGG_OTHERS) return weakLevels(*value.a);
    const std::string levels = value.kind == Expr::CHAR_LIT   ? std::string(1, value.charValue)
                               : value.kind == Expr::BITS_LIT ? value.spelling
                                                              : "";
    return levels.find_first_not_of("HL") == std::string::npos ? levels : "";
}

//! Whether a statement reads the time, which has no events: a combinational block would run
//! whenever it changes
bool Lowering::readsTime(const Concurrent& stmt) const {
    const auto reads = [&](const ExprP& exprp) {
        return exprp && anyPart(*exprp, [](const Expr& part) {
                   return (part.kind == Expr::ATTR
                           && (part.text == "last_event" || part.text == "last_active"))
                          || (callsStandard(part) && part.text == "now");
               });
    };
    return reads(stmt.target) || reads(stmt.value)
           || std::any_of(stmt.alternatives.begin(), stmt.alternatives.end(),
                          [&](const std::pair<ExprP, ExprP>& alt) {
                              return reads(alt.first) || reads(alt.second);
                          });
}

//! The sequential statement in the process that a concurrent statement stands for (IEEE
//! 1076-2008 11.4 to 11.6)
static StmtP sequentialOf(const Concurrent& conc) {
    const auto clone = [](const ExprP& exprp) { return exprp ? cloneExpr(*exprp) : ExprP{}; };
    const auto newAssign = [&](const ExprP& value) {
        StmtP assignp = std::make_unique<Stmt>(Stmt::ASSIGN);
        assignp->flp = conc.flp;
        assignp->target = clone(conc.target);
        assignp->value = clone(value);
        return assignp;
    };
    StmtP stmtp;
    if (conc.kind == Concurrent::CALL) {
        stmtp = std::make_unique<Stmt>(Stmt::CALL);
        stmtp->flp = conc.flp;
        stmtp->value = clone(conc.value);
    } else if (conc.kind == Concurrent::ASSERT) {
        stmtp = std::make_unique<Stmt>(Stmt::ASSERT);
        stmtp->flp = conc.flp;
        stmtp->value = clone(conc.target);
        stmtp->message = clone(conc.value);
        stmtp->severity = conc.severity;
        stmtp->severityExpr = clone(conc.severityExpr);
    } else if (conc.kind == Concurrent::COND_ASSIGN) {
        stmtp = std::make_unique<Stmt>(Stmt::IF);
        stmtp->flp = conc.flp;
        for (std::size_t i = 0; i < conc.alternatives.size(); ++i) {
            std::vector<StmtP> body;
            body.push_back(newAssign(conc.alternatives[i].first));
            body[0]->delays = cloneDelays(conc.delays, i, 1);
            stmtp->branches.emplace_back(clone(conc.alternatives[i].second), std::move(body));
        }
    } else {
        stmtp = newAssign(conc.value);
        stmtp->delays = cloneDelays(conc.delays);
    }
    return stmtp;
}

//! Lower a concurrent statement as the process it stands for
void Lowering::emitAsProcess(const Concurrent& conc) {
    Process process;
    process.flp = conc.flp;
    process.hasSensitivity = true;
    process.concurrent = true;
    process.body.push_back(sequentialOf(conc));
    lowerProcess(process);
}

//! Whether an assignment leaves its target as it is under some condition
bool Lowering::holdsTarget(const Concurrent& stmt) {
    const auto unaffected = [](const ExprP& value) { return value->kind == Expr::UNAFFECTED; };
    return (!stmt.alternatives.empty() && stmt.alternatives.back().second)
           || std::any_of(stmt.alternatives.begin(), stmt.alternatives.end(),
                          [&](const auto& alternative) { return unaffected(alternative.first); });
}

//! Lower a concurrent assertion, or an assignment that always gives its target a value. Null if
//! there is nothing to emit.
AstNodeStmt* Lowering::lowerWire(const Concurrent& stmt) {
    if (stmt.kind == Concurrent::ASSERT) {
        return assertBody(stmt.flp, *stmt.target, stmt.value.get(), stmt.severity,
                          stmt.severityExpr.get());
    }
    if (stmt.target->kind == Expr::AGG_POSITIONAL || stmt.target->kind == Expr::AGG_NAMED) {
        return lowerAggregateAssign(stmt.flp, *stmt.target, *stmt.value, false, true);
    }
    AstNodeExpr* const lhsp = lowerDesignator(*stmt.target, true);
    if (!lhsp) return nullptr;
    const VType ltype = typeOfLowered(*stmt.target, lhsp);
    // A bare `x <= unaffected;` never assigns x. The target is lowered first, so its name
    // is still checked. A whole null array is a no-op, and a zero-width assignment fails in
    // V3Width. The value of a null string is lowered all the same, as its length may vary.
    const bool unaffected
        = stmt.kind == Concurrent::ASSIGN && stmt.value->kind == Expr::UNAFFECTED;
    const bool isNull = ltype.isVector() && ltype.width == 0;
    if (unaffected || (isNull && !isCharacterArray(ltype))) {
        lhsp->deleteTree();
        return nullptr;
    }
    AstNodeExpr* const rhsp = stmt.kind == Concurrent::COND_ASSIGN
                                  ? lowerAlternatives(stmt, ltype)
                                  : lowerValue(*stmt.value, ltype, "assignment value");
    if (!rhsp || isNull) {
        if (rhsp) rhsp->deleteTree();
        lhsp->deleteTree();
        return nullptr;
    }
    return new AstAssignW{stmt.flp, lhsp, rhsp};
}

//! Lower a concurrent assignment or assertion as a continuous one, or as the process it stands
//! for where only that has its meaning
void Lowering::emitConcurrentAssign(const Concurrent& stmt) {
    if (stmt.kind == Concurrent::COND_ASSIGN
        && (stmt.target->kind == Expr::AGG_POSITIONAL || stmt.target->kind == Expr::AGG_NAMED)) {
        unsupportedError(stmt.flp, "aggregate target in a conditional assignment");
        return;
    }
    if (isDelayed(stmt.delays) || readsTime(stmt) || holdsTarget(stmt)) {
        emitAsProcess(stmt);
        return;
    }
    EventTests tests;
    AstNodeStmt* stmtsp = nullptr;
    bool ordered = false;
    {
        // A failure leaves statements behind, so they are dropped
        const StatementSink sink{*this};
        VL_RESTORER(m_eventTestsp);
        m_eventTestsp = &tests;
        stmtsp = lowerWire(stmt);
        // What stops the simulation or prints something must only run for the value that is taken
        ordered = !stmt.alternatives.empty() && canReport(m_pendingStmtp);
        if (stmtsp) stmtsp = takePendingFor(stmtsp);
        discardPendingStmts();
    }
    if (!tests.empty() || ordered) {
        for (const EventTest& test : tests) test.deleteTree();
        if (!stmtsp) return;
        stmtsp->deleteTree();
        emitAsProcess(stmt);
        return;
    }
    if (!stmtsp) return;
    const std::string levels
        = stmt.kind == Concurrent::ASSIGN ? weakLevels(*stmt.value) : std::string{};
    if (!levels.empty() && VN_IS(stmtsp, AssignW) && isElement(VN_AS(stmtsp, AssignW)->lhsp())) {
        m_designp->pulls.emplace(stmtsp, levels);
    } else {
        const auto refused = [](const auto& alt) { return refuseWeak(*alt.first); };
        if ((stmt.kind == Concurrent::ASSIGN && refuseWeak(*stmt.value))
            || std::any_of(stmt.alternatives.begin(), stmt.alternatives.end(), refused)) {
            stmtsp->deleteTree();
            return;
        }
    }
    std::vector<AstNodeExpr*> signalps;
    addStatementSignals(*sequentialOf(stmt), signalps);
    emitWire(stmt.flp, stmtsp, signalps, stmt.association);
}

//######################################################################
// Entry point

//! Elaborate a generic-package instance into the table under the instance name.

}  // namespace vhdlnative
