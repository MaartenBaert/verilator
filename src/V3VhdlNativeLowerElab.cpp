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
#include <fstream>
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
    const auto registerString
        = [&](FileLine* flp, const std::string& folded, const std::string& text) {
              // A string generic's value is fixed at elaboration, so register it as a typed
              // constant of packed 8-bit character codes rather than a variable; that lets a
              // reference fold, e.g. `if val = "one" generate`. An empty string is the
              // null string `1 to 0`: it has no characters, but its bounds and length are
              // still values the design can read.
              const VType type = stringType(flp, static_cast<int>(text.size()));
              AstConst* const valuep = makeStringConst(flp, text);
              m_ownedConsts.push_back(std::unique_ptr<AstConst>(valuep));
              m_constValues[folded] = m_ownedConsts.back().get();
              m_constTypes[folded] = type;
          };
    for (const GenericDecl& gen : generics) {
        for (const auto& name : gen.names) {
            if (unbound) continue;  // An earlier generic has no value, so nothing can elaborate
            if (gen.isType) {
                if (bindingsp) {
                    const auto it = bindingsp->find(name.first);
                    if (it != bindingsp->end() && it->second.isType) {
                        if (!probe) { m_types[name.first] = it->second.typeValue; }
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
                if (bindingsp) {
                    const auto it = bindingsp->find(name.first);
                    if (it != bindingsp->end() && it->second.subp) {
                        if (!probe) {
                            declareName(name.first);
                            m_subprograms[name.first].push_back(m_genericActuals.at(name.first));
                        }
                        continue;
                    }
                }
                if (!probe) {
                    ok = false;  // A subprogram generic has no elaboratable default
                    unbound = true;
                }
                continue;
            }
            if (gen.type.mark == "real") {
                if (bindingsp) {
                    const auto it = bindingsp->find(name.first);
                    if (it != bindingsp->end() && it->second.isReal) {
                        if (!probe) m_realConsts[name.first] = it->second.realValue;
                        continue;
                    }
                }
                double realDefault = 0.0;
                if (gen.init && evalReal(*gen.init, realDefault)) {
                    if (!probe) m_realConsts[name.first] = realDefault;
                } else if (!probe) {
                    ok = false;  // No default, so only a binding can elaborate the base
                    unbound = true;
                }
                continue;
            }
            if (gen.type.mark == "string") {
                if (bindingsp) {
                    const auto it = bindingsp->find(name.first);
                    if (it != bindingsp->end() && it->second.isString) {
                        if (!probe) registerString(gen.flp, name.first, it->second.stringValue);
                        continue;
                    }
                }
                // A default may also be an empty or logic-character string, which parses
                // as a bit-string literal, or a constant that holds one
                std::string defaultText;
                if (gen.init && stringOperandText(*gen.init, defaultText)) {
                    if (!probe) registerString(gen.flp, name.first, defaultText);
                } else if (!probe) {
                    ok = false;  // No default, so only a binding can elaborate the base
                    unbound = true;
                }
                continue;
            }
            if (bindingsp) {
                const auto it = bindingsp->find(name.first);
                if (it != bindingsp->end()) {
                    if (it->second.isInt) {
                        m_consts[name.first] = it->second.intValue;
                        VType declared;
                        if (resolveType(gen.type, declared)) m_constTypes[name.first] = declared;
                    } else {
                        m_ownedConsts.push_back(
                            std::unique_ptr<AstConst>(it->second.valuep->cloneTree(false)));
                        m_constValues[name.first] = m_ownedConsts.back().get();
                        if (it->second.hasValueType) {
                            // The declared type, with the bounds this instance's actual gave
                            m_constTypes[name.first] = it->second.valueType;
                        } else if (unconstrainedVectorSpec(gen.type)) {
                            m_constTypes[name.first] = typeOfDType(it->second.valuep->dtypep());
                        } else {
                            VType declared;
                            if (resolveType(gen.type, declared)) {
                                m_constTypes[name.first] = declared;
                            }
                        }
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
                int64_t value = 0;
                if (evalInt(*gen.init, value)) m_consts[name.first] = value;
                continue;
            }
            emitConstant({name}, gen.type, gen.init.get(), gen.flp, false);
        }
    }
    return ok;
}

void Lowering::importPackage(const std::string& name, const std::string& only, bool direct) {
    m_actualTypes.clear();
    m_stdUses.insert(only.empty() ? name : name + "." + only);
    if (!m_packagesp) return;
    const auto pkgIt = m_packagesp->packages.find(name);
    if (pkgIt == m_packagesp->packages.end()) return;  // Standard package: intrinsics
    const PackageInfo& info = pkgIt->second;
    importInfo(info, name, only, direct);
    if (info.privatep && name == m_unitName) importInfo(*info.privatep, name, only, direct);
}

void Lowering::importInfo(const PackageInfo& info, const std::string& name,
                          const std::string& only, bool direct) {
    // The unit's own specification is imported by no use clause: those names are its own
    // and it publishes them as the specification already did
    const bool ownSpec = !m_unitName.empty() && name == m_unitName;
    const PackageInfo* ownp = nullptr;
    if (!m_unitName.empty() && !ownSpec) {
        const auto ownIt = m_packagesp->packages.find(m_unitName);
        if (ownIt != m_packagesp->packages.end()) ownp = &ownIt->second;
    }
    // A single-declaration use makes only the declaration it names visible, and none is
    // visible where the package itself declares the name, unless both can be overloaded
    // (IEEE 1076-2008 12.4)
    // A type brings along its enumeration literals, and the operators the package declares
    // for it (IEEE 1076-2008 12.4)
    const auto namedType = only.empty() ? info.types.end() : info.types.find(only);
    const auto comesWithType = [&](const std::string& key) {
        if (namedType == info.types.end()) return false;
        if (namedType->second.kind == VType::ENUM && namedType->second.declares(key)) return true;
        return !key.empty() && key[0] != '\''
               && (!std::isalpha(static_cast<unsigned char>(key[0])) || isReservedWord(key));
    };
    const auto wants = [&](const std::string& key, bool overloadable = false) {
        // A name brings along its attributes, `only'name`, and an attribute its type, `'only`
        const bool attribute = key == "'" + only || !key.compare(0, only.size() + 1, only + "'");
        if (!only.empty() && key != only && !attribute && !comesWithType(key)) return false;
        for (const PackageInfo* infop = ownp; infop; infop = infop->privatep.get()) {
            if (!infop->declared.count(key)) continue;
            return overloadable && (infop->enumConsts.count(key) || m_subprograms.count(key));
        }
        return true;
    };
    // Two use clauses that make one name visible leave it not directly visible, so a
    // reference to it is an error (IEEE 1076-2008 12.4). Only a `use` clause counts: a
    // name imported to resolve a selected name is not directly visible there. A name the
    // unit declares itself wins and is not recorded, so it neither becomes ambiguous nor
    // keeps a package from publishing a name it declares. A type already has its own
    // ambiguity check, so the last argument marks one to skip the object check.
    const auto noteImport = [&](const std::string& key, bool inserted, bool isType) {
        if (inserted) m_imported.insert(key);
        if (ownSpec) return;
        if (inserted) {
            m_useImported.insert(key);
        } else if (!m_useImported.count(key)) {
            return;  // A local declaration, or a name that was already there
        }
        if (isType || !direct) return;
        const auto fromIt = m_objectFrom.find(key);
        if (fromIt == m_objectFrom.end()) {
            if (inserted) m_objectFrom[key] = name;
        } else if (fromIt->second != name) {
            m_ambiguousObjects.insert(key);
        }
    };
    for (const auto& alias : info.aliases) {
        if (!wants(alias.first)) continue;
        if (m_aliases.count(alias.first)) continue;
        m_aliases[alias.first] = alias.second;
        noteImport(alias.first, true, false);
    }

    for (const auto& type : info.types) {
        if (!wants(type.first)) continue;
        const auto existing = m_types.find(type.first);
        if (existing != m_types.end()) {
            if (direct && !existing->second.typeName.empty() && !type.second.typeName.empty()
                && existing->second.typeName != type.second.typeName) {
                m_ambiguousTypes.insert(type.first);
            }
            continue;
        }
        m_types[type.first] = type.second;
        noteImport(type.first, true, true);
    }
    for (const auto& constant : info.consts) {
        if (!wants(constant.first)) continue;
        if (m_consts.count(constant.first) || m_constValues.count(constant.first)) {
            noteImport(constant.first, false, false);
            continue;
        }
        m_consts[constant.first] = constant.second;
        noteImport(constant.first, true, false);
    }
    for (const auto& signal : info.signals) {
        if (!wants(signal.first)) continue;
        if (m_scope.count(signal.first)) {
            noteImport(signal.first, false, false);
            continue;
        }
        m_scope[signal.first] = VarInfo{signal.second.varp, signal.second.type};
        if (!isResolvedType(signal.second.type)) {
            m_designp->unresolvedSignals.insert(signal.second.varp);
        }
        noteImport(signal.first, true, false);
    }
    for (const auto& value : info.constValues) {
        if (!wants(value.first)) continue;
        if (m_consts.count(value.first) || m_constValues.count(value.first)) {
            noteImport(value.first, false, false);
            continue;
        }
        m_ownedConsts.push_back(std::unique_ptr<AstConst>(value.second->cloneTree(false)));
        m_constValues[value.first] = m_ownedConsts.back().get();
        noteImport(value.first, true, false);
    }
    for (const auto& type : info.constTypes) {
        if (!wants(type.first)) continue;
        if (m_constTypes.count(type.first)) continue;
        m_constTypes[type.first] = type.second;
    }
    for (const auto& realConst : info.realConsts) {
        if (!wants(realConst.first)) continue;
        if (m_realConsts.count(realConst.first)) {
            noteImport(realConst.first, false, false);
            continue;
        }
        m_realConsts[realConst.first] = realConst.second;
        noteImport(realConst.first, true, false);
    }
    if (only.empty()) {
        m_ambiguousLiterals.insert(info.ambiguousLiterals.begin(), info.ambiguousLiterals.end());
    }
    for (const auto& literal : info.enumConsts) {
        if (!wants(literal.first, true)) continue;
        const auto existing = m_enumConsts.find(literal.first);
        if (existing != m_enumConsts.end()) {
            if (existing->second->dtypep() != literal.second->dtypep()) {
                m_ambiguousLiterals.insert(literal.first);
            }
            continue;
        }
        m_ownedConsts.push_back(std::unique_ptr<AstConst>(literal.second->cloneTree(false)));
        m_enumConsts[literal.first] = m_ownedConsts.back().get();
        m_imported.insert(literal.first);
    }
    for (const auto& component : info.components) {
        if (!wants(component.first)) continue;
        if (m_components.count(component.first)) {  // A local declaration wins
            noteImport(component.first, false, false);
            continue;
        }
        m_components[component.first] = component.second;
        noteImport(component.first, true, false);
    }
    // Of the operators that come with a type, only the ones on that type
    const auto onNamedType = [&](const SubprogramDecl& subp) {
        return std::any_of(
            subp.formals.begin(), subp.formals.end(), [&](const FormalDecl& formal) {
                const auto it = info.types.find(formal.type.mark);
                return it != info.types.end() && it->second.typeName == namedType->second.typeName;
            });
    };
    for (const SubprogramDecl* const subp : info.subprograms) {
        if (!wants(subp->name, true)) continue;
        if (!only.empty() && subp->name != only && !onNamedType(*subp)) continue;
        std::vector<SubprogramRef>& refs = m_subprograms[subp->name];
        const bool known = std::any_of(refs.begin(), refs.end(), [&](const SubprogramRef& ref) {
            return ref.declp == subp && ref.unit == name;
        });
        if (known) continue;
        // A declaration this unit makes itself hides an imported homograph, so importing
        // it again must not undo that (IEEE 1076-2008 12.4)
        if (!ownSpec && std::any_of(refs.begin(), refs.end(), [&](const SubprogramRef& ref) {
                return (!ref.imported || ref.ownSpec) && homograph(*ref.declp, *subp);
            })) {
            continue;
        }
        refs.push_back(SubprogramRef{subp, -1, -1, true, ownSpec, name, nullptr});
        m_imported.insert(subp->name);
    }
    // A synonym is resolved here, where the subprogram it designates is visible too
    for (const AliasDecl* const aliasp : info.subprogramAliases) {
        if ((!only.empty() && aliasp->name != only) || !wants(aliasp->name, true)) continue;
        registerSubprogramAlias(*aliasp);
    }
}

void Lowering::eraseObject(const std::string& folded) {
    m_scope.erase(folded);
    m_consts.erase(folded);
    m_preConsts.erase(folded);
    m_constValues.erase(folded);
    m_constTypes.erase(folded);
    m_realConsts.erase(folded);
    m_types.erase(folded);
    m_ambiguousTypes.erase(folded);
    m_aliases.erase(folded);
    m_components.erase(folded);
    m_useImported.erase(folded);
    m_objectFrom.erase(folded);
    m_ambiguousObjects.erase(folded);
}

void Lowering::declareName(const std::string& folded, bool overloadable) {
    if (!m_imported.count(folded)) return;
    eraseObject(folded);
    if (overloadable) return;
    m_enumConsts.erase(folded);
    m_ambiguousLiterals.erase(folded);
    m_subprograms.erase(folded);
    m_imported.erase(folded);
}

bool Lowering::rejectAmbiguous(FileLine* flp, const std::string& folded,
                               const std::string& spelling) {
    if (!m_ambiguousObjects.count(folded)) return false;
    flp->v3error("VHDL: '" + spelling
                 + "' is made visible by more than one use clause (IEEE 1076-2008 12.4).");
    return true;
}

//! What a body of the package sees: the package's own declarations, then what its `use`
//! clauses make visible (IEEE 1076-2008 12.3, 12.4). Nothing of the unit that calls it is
//! visible there, so one scope serves every call until another package is published.
const Lowering::ScopeSave& Lowering::packageScope(const std::string& name) const {
    // The tables are the caller's again on return, so a const folder may build a scope too
    Lowering& self = const_cast<Lowering&>(*this);
    PackageScope& entry = self.m_packageScopes[name];
    if (entry.serial == m_packageSerial) return entry.scope;
    const ScopeGuard guard{self};
    self.restoreScope(ScopeSave{});
    const std::string savedUnit = m_unitName;
    self.m_unitName = name;
    self.importPackage(name);
    for (const auto& use : m_packagesp->packages.at(name).uses) {
        self.importPackage(use.first, use.second, true);
    }
    self.m_unitName = savedUnit;
    entry.scope = self.saveScope();
    entry.serial = m_packageSerial;
    return entry.scope;
}

//! What the interface of an entity sees without its generics: what its `use` clauses make
//! visible, and its own types
const Lowering::ScopeSave& Lowering::entityScope(const EntityUnit& entity) const {
    const auto found = m_entityScopes.find(&entity);
    if (found != m_entityScopes.end()) return found->second;
    Lowering& self = const_cast<Lowering&>(*this);
    const ScopeGuard guard{self};
    self.restoreScope(ScopeSave{});
    for (const auto& use : entity.uses) self.importPackage(use.pkg, use.decl, true);
    for (const TypeDecl& typeDecl : entity.types) self.registerType(typeDecl);
    return self.m_entityScopes[&entity] = self.saveScope();
}

//! Add what one more emission of a package publishes to its existing entry
static void mergePackageInfo(PackageInfo& dest, PackageInfo& info) {
    for (const auto& alias : info.aliases) dest.aliases[alias.first] = alias.second;
    for (const auto& type : info.types) dest.types[type.first] = type.second;
    for (const auto& constant : info.consts) dest.consts[constant.first] = constant.second;
    for (const auto& value : info.constValues) dest.constValues[value.first] = value.second;
    for (const auto& type : info.constTypes) dest.constTypes[type.first] = type.second;
    for (const auto& literal : info.enumConsts) dest.enumConsts[literal.first] = literal.second;
    for (const auto& realConst : info.realConsts) {
        dest.realConsts[realConst.first] = realConst.second;
    }
    for (std::unique_ptr<AstConst>& constp : info.owned) dest.owned.push_back(std::move(constp));
    for (const SubprogramDecl* const subp : info.subprograms) {
        if (std::find(dest.subprograms.begin(), dest.subprograms.end(), subp)
            == dest.subprograms.end()) {
            dest.subprograms.push_back(subp);
        }
    }
    for (const auto& signal : info.signals) dest.signals[signal.first] = signal.second;
    for (const auto& component : info.components) {
        dest.components[component.first] = component.second;
    }
    dest.ambiguousLiterals.insert(info.ambiguousLiterals.begin(), info.ambiguousLiterals.end());
    dest.declared.insert(info.declared.begin(), info.declared.end());
    for (const auto& use : info.uses) {
        if (std::find(dest.uses.begin(), dest.uses.end(), use) == dest.uses.end()) {
            dest.uses.push_back(use);
        }
    }
    for (const AliasDecl* const aliasp : info.subprogramAliases) {
        dest.subprogramAliases.push_back(aliasp);
    }
    if (info.privatep) mergePackageInfo(*dest.privatep, *info.privatep);
}

//! Complete the constants this unit deferred because a call had no body yet. They run
//! after the unit's own constants, because the call may name one of them, and only the
//! unit that declared one completes it: the scope of another unit is not its own
void Lowering::completeDeferredConsts() {
    std::vector<DeferredConst> owned;
    std::vector<DeferredConst> others;
    for (const DeferredConst& deferred : m_deferredConsts) {
        (deferred.owner == m_unitName ? owned : others).push_back(deferred);
    }
    m_deferredConsts = std::move(others);
    for (const DeferredConst& deferred : owned) {
        // A later pass may already have emitted it now that the bodies are read
        bool present = false;
        for (const auto& name : deferred.names) {
            if (m_consts.count(name.first) || m_constValues.count(name.first)) present = true;
        }
        if (present) continue;
        emitConstant(deferred.names, *deferred.typep, deferred.initp, deferred.flp, true);
    }
    // A type that names a constant this unit could not complete waits for the pass that
    // does complete it, rather than reporting the name as unknown
    const bool stillDeferred
        = std::any_of(m_deferredConsts.begin(), m_deferredConsts.end(),
                      [&](const DeferredConst& d) { return d.owner == m_unitName; });
    if (!stillDeferred) finishDeferredTypes();
}

//! Declare a signal of a package specification. The first emission creates the variable in
//! a package of its own; a later one (for deferred constants) reuses the variable already
//! published, so the signal is never declared twice.
void Lowering::emitPackageSignal(const PackageUnit& pkg, const Decl& decl,
                                 const std::string& pubName, const PackageTable::Impl& table) {
    VType type;
    if (!resolveType(decl.type, type)) return;
    if (rejectUnmodelledObject(type, decl.flp)) return;
    const auto pkgIt = table.packages.find(pubName);
    for (const auto& name : decl.names) {
        if (!reserveName(name.first, name.second, decl.flp)) continue;
        const bool reused
            = pkgIt != table.packages.end() && pkgIt->second.signals.count(name.first);
        PackageSignal signal;
        if (reused) {
            signal = pkgIt->second.signals.at(name.first);
        } else {
            if (!m_pkgp) {
                m_pkgp = new AstPackage{pkg.flp, pubName, pkg.libname};
                m_pkgp->inLibrary(pkg.inLibrary);
                m_rootp->addModulesp(m_pkgp);
            }
            AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, name.first, type.dtp};
            traceDeclared(varp);
            m_pkgp->addStmtsp(varp);
            if (!isResolvedType(type)) m_designp->unresolvedSignals.insert(varp);
            signal = PackageSignal{varp, m_pkgp, type};
        }
        m_packageSignals[name.first] = signal;
        m_scope[name.first] = VarInfo{signal.varp, type};
        if (!reused) emitInitialValue(m_pkgp, signal.varp, type, decl.init.get());
    }
    if (!m_pkgp) return;
    emitDefaultValues(m_pkgp);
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

//! What a package publishes, taken from the tables its emission filled; clears them. It
//! publishes only what it declares: a `use` clause makes names visible in the package alone,
//! not in the units that use it (IEEE 1076-2008 12.4). `specp` is what its specification
//! published, for a body.
PackageInfo Lowering::publishedInfo(const PackageUnit& pkg, const PackageInfo* specp) {
    PackageInfo info;
    info.privatep = std::make_unique<PackageInfo>();
    PackageInfo& priv = *info.privatep;
    // A body also completes constants its specification declares
    if (specp) info.declared = specp->declared;
    const auto declare = [&](const std::string& name) {
        (pkg.isBody && !info.declared.count(name) ? priv : info).declared.insert(name);
    };
    for (const TypeDecl& type : pkg.types) {
        declare(type.name);
        for (const auto& literal : type.literals) declare(literal.first);
    }
    for (const Decl& decl : pkg.decls) {
        for (const auto& name : decl.names) declare(name.first);
    }
    for (const AliasDecl& alias : pkg.aliases) declare(alias.name);
    for (const ComponentDecl& component : pkg.components) declare(component.name);
    for (const SubprogramDecl& subp : pkg.subprograms) declare(subp.name);
    for (const GenericDecl& gen : pkg.generics) {
        for (const auto& name : gen.names) declare(name.first);
    }
    const auto publish = [&](const auto& table, auto PackageInfo::* const memberp) {
        table.forEach([&](const auto& entry) {
            for (PackageInfo* const infop : {&info, &priv}) {
                if (!infop->declared.count(entry.first)) continue;
                (infop->*memberp)[entry.first] = entry.second;
                return;
            }
        });
    };
    publish(m_aliases, &PackageInfo::aliases);
    for (PackageInfo* const infop : {&info, &priv}) {
        for (auto& alias : infop->aliases) alias.second.unit = m_unitName;
    }
    publish(m_types, &PackageInfo::types);
    publish(m_consts, &PackageInfo::consts);
    publish(m_constValues, &PackageInfo::constValues);
    publish(m_constTypes, &PackageInfo::constTypes);
    publish(m_enumConsts, &PackageInfo::enumConsts);
    publish(m_realConsts, &PackageInfo::realConsts);
    for (const std::string& literal : m_ambiguousLiterals.materialize()) {
        if (info.declared.count(literal)) info.ambiguousLiterals.insert(literal);
        if (priv.declared.count(literal)) priv.ambiguousLiterals.insert(literal);
    }
    info.owned = std::move(m_ownedConsts);
    info.signals = std::move(m_packageSignals);
    for (const ComponentDecl& component : pkg.components) {
        (info.declared.count(component.name) ? info : priv).components[component.name]
            = &component;
    }
    // A declaration only the body makes is private to it, unless it completes one the
    // specification published; poc's configuration declares `ite` in its body, and
    // open-logic's `ppcOr` calls `log2ceil` of the math package, which is inlined with that
    // package's scope
    m_subprograms.forEach([&](const auto& entry) {
        for (const SubprogramRef& ref : entry.second) {
            if (ref.imported) continue;
            const bool completesSpec = std::any_of(
                entry.second.begin(), entry.second.end(), [&](const SubprogramRef& other) {
                    return other.ownSpec && homograph(*other.declp, *ref.declp);
                });
            std::vector<const SubprogramDecl*>& decls
                = (pkg.isBody && !completesSpec ? priv : info).subprograms;
            if (std::find(decls.begin(), decls.end(), ref.declp) == decls.end()) {
                decls.push_back(ref.declp);
            }
        }
    });
    for (const auto& use : pkg.uses) {
        const std::pair<std::string, std::string> entry{use.pkg, use.decl};
        if (std::find(info.uses.begin(), info.uses.end(), entry) == info.uses.end()) {
            info.uses.push_back(entry);
        }
    }
    for (const AliasDecl& alias : pkg.aliases) {
        if (alias.hasSignature) {
            (info.declared.count(alias.name) ? info : priv).subprogramAliases.push_back(&alias);
        }
    }
    m_types.clear();
    m_consts.clear();
    m_constValues.clear();
    m_constTypes.clear();
    m_enumConsts.clear();
    m_ambiguousLiterals.clear();
    m_realConsts.clear();
    m_preConsts.clear();
    m_ownedConsts.clear();
    m_aliases.clear();
    return info;
}

void Lowering::emitPackage(const PackageUnit& pkg, PackageTable::Impl& table,
                           const GenericBindings* bindingsp, const std::string& publishName) {
    const std::string& pubName = publishName.empty() ? pkg.name : publishName;
    m_unitName = pubName;

    // A package sees its own declarations and the packages its `use` clauses name
    m_types.clear();
    m_consts.clear();
    m_constValues.clear();
    m_constTypes.clear();
    m_enumConsts.clear();
    m_ambiguousLiterals.clear();
    m_preConsts.clear();
    m_ownedConsts.clear();
    ++m_packageSerial;  // A package scope built since the last one holds the constants freed here
    m_imported.clear();
    m_useImported.clear();
    m_objectFrom.clear();
    m_ambiguousObjects.clear();
    m_ambiguousTypes.clear();
    m_arrayDtypes.clear();
    m_enumDtypes.clear();
    m_exprTypes.clear();
    m_stdUses.clear();
    m_scope.clear();
    m_aliases.clear();
    m_subprograms.clear();
    m_components.clear();
    m_pkgp = nullptr;
    m_packageSignals.clear();
    // A body is nested in its specification, so what the specification declares, and what
    // its `use` clauses made visible to it, is visible in the body too. The specification
    // is always published first: lowerPackages runs a pass over the specifications before
    // any body, and an instance emits its specification directly before its body.
    const auto specIt = table.packages.find(pubName);
    const PackageInfo* const specp
        = pkg.isBody && specIt != table.packages.end() ? &specIt->second : nullptr;
    if (specp) importPackage(pubName);
    // The packages named by the unit's `use` clauses are visible here as well, as they
    // are in an entity or an architecture. A name the package declares itself hides them.
    for (const auto& use : pkg.uses) importPackage(use.pkg, use.decl, true);
    // The specification's use clauses reach the body as well (IEEE 1076-2008 12.4, 12.1)
    if (specp) {
        for (const auto& use : specp->uses) importPackage(use.first, use.second, true);
    }
    m_moduleScope = saveScope();
    // A generic package is emitted once per instance, with its generics already bound
    if (bindingsp) registerGenerics(pkg.generics, bindingsp, false);
    // Integer constants are folded first so a type range (a record element, an array
    // bound, an integer subtype) that names one resolves during type registration,
    // exactly as an entity or architecture prescans before registering its types.
    preScanIntConstants(pkg.decls);
    // A view may name an alias of an earlier view, and such an alias needs no type to resolve
    for (const AliasDecl& alias : pkg.aliases) {
        if (!alias.hasSignature && !alias.mark.flp) registerAlias(alias);
    }
    registerTypes(pkg.types, pkg.decls);
    registerComponents(pkg.components);
    // Subprograms are visible to the declarative items below, including deferred
    // constants, and to an alias renaming one of them
    registerSubprograms(pkg.subprograms, -1);
    for (const AliasDecl& alias : pkg.aliases) registerAlias(alias);
    // Preliminary snapshot: a constant's value may already call a subprogram, whose body
    // evaluates against this scope and not against whatever the caller has
    m_moduleScope = saveScope();
    for (const Decl& decl : pkg.decls) {
        if (decl.kind == Decl::SIGNAL) {
            emitPackageSignal(pkg, decl, pubName, table);
            continue;
        }
        // A deferred integer constant takes the value its package body gives it, so that
        // a type declared before the body is read can name it
        if (!decl.init && !pkg.isBody) {
            const auto bodyIt = m_bodyIntConsts.find(pkg.name);
            VType constType;
            if (bodyIt != m_bodyIntConsts.end() && resolveType(decl.type, constType)
                && constType.isInt()) {
                for (const auto& name : decl.names) {
                    const auto valueIt = bodyIt->second.find(name.first);
                    if (valueIt == bodyIt->second.end()
                        || !reserveName(name.first, name.second, decl.flp))
                        continue;
                    m_consts[name.first] = valueIt->second;
                    m_constTypes[name.first] = constType;
                }
            }
        }
        emitConstant(decl.names, decl.type, decl.init.get(), decl.flp, !pkg.isBody);
        // A subprogram of this unit evaluates against what the unit has declared before
        // it, so a body that reads a constant declared earlier in the same package body
        // sees it (IEEE 1076-2008 12.2)
        m_moduleScope = saveScope();
    }
    completeDeferredConsts();

    PackageInfo info = publishedInfo(pkg, specp);
    ++m_packageSerial;  // The package exports in the table change from here

    const auto existing = table.packages.find(pubName);
    if (existing == table.packages.end()) {
        table.packages.emplace(pubName, std::move(info));
        return;
    }
    // A package body (or a repeated declaration) adds to what is already published
    mergePackageInfo(existing->second, info);
}

bool Lowering::emitPrelude(const EntityUnit& entity, const Architecture& arch,
                           const GenericBindings* bindingsp) {
    m_subprograms.clear();  // Packages published these only through importPackage
    m_components.clear();
    m_objectFrom.clear();
    m_ambiguousObjects.clear();
    for (const auto& use : entity.uses) importPackage(use.pkg, use.decl, true);
    for (const auto& use : arch.uses) importPackage(use.pkg, use.decl, true);

    // A type's range may call a pure function, so make the subprograms visible
    // before registering any type
    registerSubprograms(entity.subprograms, -1);
    registerSubprograms(arch.subprograms, -1);
    // The scope an inlined body evaluates against, taken before the first item that may
    // call a subprogram -- a type's range or a generic default -- and taken again below
    // once the generics and the architecture's types are registered as well
    m_moduleScope = saveScope();

    // Types are visible to the whole declarative part. A type's range may depend on
    // an integer constant, which may in turn depend on a generic, so register the
    // pieces in dependency order.
    preScanIntConstants(entity.decls);
    registerTypes(entity.types, entity.decls);
    registerComponents(entity.components);

    // Generics are constants visible to the port clause and the architecture
    if (registerGenerics(entity.generics, bindingsp, false)) return true;
    m_modp = nullptr;
    m_scope.clear();
    m_consts.clear();
    m_constValues.clear();
    m_constTypes.clear();
    m_enumConsts.clear();
    m_ambiguousLiterals.clear();
    m_ownedConsts.clear();
    m_types.clear();
    m_deferredTypes.clear();
    m_preConsts.clear();
    return false;
}

void Lowering::emitEntityDecls(const EntityUnit& entity, const Architecture& arch) {
    // With generics bound, integer constants can size the architecture's types
    preScanIntConstants(entity.decls);
    preScanIntConstants(arch.decls);

    // Entity declarative items are visible to every architecture of the entity
    int entityVarSeq = 0;
    for (const Decl& decl : entity.decls) {
        if (decl.kind == Decl::CONSTANT) {
            emitModuleConstant(decl, "__Vext_");
            // A subprogram of this declarative part evaluates against what the unit has
            // declared before it (IEEE 1076-2008 12.2)
            m_moduleScope = saveScope();
            continue;
        }
        VType type;
        if (!resolveType(decl.type, type)) continue;
        if (rejectUnmodelledObject(type, decl.flp)) continue;
        for (const auto& name : decl.names) {
            if (!reserveName(name.first, name.second, decl.flp)) continue;
            const std::string mangled
                = "__Vext_" + std::to_string(++entityVarSeq) + "__" + name.first;
            AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, mangled, type.dtp};
            traceDeclared(varp);
            m_modp->addStmtsp(varp);
            m_scope[name.first] = VarInfo{varp, type};
            if (decl.kind == Decl::VARIABLE) m_variables.insert(varp);
            if (decl.kind == Decl::SIGNAL && !isResolvedType(type)) {
                m_designp->unresolvedSignals.insert(varp);
            }
            emitInitialValue(m_modp, varp, type, decl.init.get());
        }
    }
    finishDeferredTypes();

    // The architecture's own types come after the entity's items, because a constraint may
    // name one of the entity's constants and the loop above emits them. A constraint may
    // call a subprogram of this unit, which reads the generics bound above.
    // A type may be named by an alias; an alias is only looked at where it is used
    for (const AliasDecl& alias : arch.aliases) {
        if (!alias.hasSignature && !alias.mark.flp) registerAlias(alias);
    }
    m_moduleScope = saveScope();
    registerTypes(arch.types, arch.decls);
    registerComponents(arch.components);
    // A subprogram alias has to exist before the declarations, whose initializers may call it
    for (const AliasDecl& alias : arch.aliases) {
        if (!alias.hasSignature) continue;
        registerAlias(alias);
    }
    // Preliminary snapshot: declarative items may already call subprograms
    m_moduleScope = saveScope();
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
        if (boundsp && unconstrainedVectorSpec(port.type)) {
            type = unconstrainedVectorType(port.type.mark);
        } else if (!resolveType(port.type, type)) {
            continue;
        }
        if (boundsp) constrainType(port.flp, type, *boundsp);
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
        for (const auto& name : port.names) {
            // A port is a declaration, so it hides a name a used package publishes
            if (!reserveName(name.first, name.second, port.flp)) continue;
            // An inout port is a net: V3Tristate connects its drivers and converts it to
            // the input plus output-enable/output pins of the two-state model.
            const VVarType varType = port.dir == PortMode::INOUT ? VVarType::WIRE : VVarType::PORT;
            AstVar* const varp = new AstVar{port.flp, varType, name.first, type.dtp};
            traceDeclared(varp);
            const VDirection direction = port.dir == PortMode::IN    ? VDirection::INPUT
                                         : port.dir == PortMode::OUT ? VDirection::OUTPUT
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
            m_scope[name.first] = VarInfo{varp, type};
            m_designp->portTypes[varp] = std::make_shared<VType>(type);
            if (!isResolvedType(type)) m_designp->unresolvedSignals.insert(varp);
            if (port.dir == PortMode::OUT) {
                AstNodeStmt* const initp
                    = port.init ? makeInitialAssign(varp, type, *port.init) : nullptr;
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
    if (!findPortView(entity, port, objType, view)) return;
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
    for (const auto& name : port.names) {
        if (!reserveName(name.first, name.second, flp)) continue;
        AstVar* const recp = new AstVar{flp, VVarType::VAR, name.first, objType.dtp};
        traceDeclared(recp);
        m_modp->addStmtsp(recp);
        m_scope[name.first] = VarInfo{recp, objType};
        emitInitialValue(m_modp, recp, objType, nullptr);
        for (const ViewInfo::Leaf& leaf : view.leaves) {
            const std::string portName = viewLeafName(name.first, leaf);
            AstVar* const varp = new AstVar{flp, VVarType::PORT, portName, leaf.dtp};
            traceDeclared(varp);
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
            m_modp->addStmtsp(new AstAlways{flp, VAlwaysKwd::CONT_ASSIGN, nullptr, assignp});
        }
    }
}

//! The type of the object a view port declares, and the leaves of the view it names
bool Lowering::findPortView(const EntityUnit& entity, const PortDecl& port, VType& objType,
                            ViewInfo& view) {
    const TypeSpec& mark = port.viewMark;
    if (mark.hasRange || !mark.constraintMark.empty() || !mark.memberConstraints.empty()) {
        unsupportedError(port.flp, "constrained interface view");
        return false;
    }
    VType viewType;
    if (!findViewByName(&entity, mark.mark, mark.pkg, port.viewConverse, viewType)) {
        port.flp->v3error("VHDL: '" + mark.mark + "' is not an interface view.");
        return false;
    }
    if (!port.viewArray) {
        if (!port.type.mark.empty()) {
            VType declared;
            if (!resolveType(port.type, declared) || declared.typeName != viewType.typeName) {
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
        || arrayType.elemp->typeName != viewType.typeName) {
        port.flp->v3error("VHDL: view '" + mark.mark + "' is not a view of the elements of '"
                          + port.type.mark + "'.");
        return false;
    }
    for (int pos = 0; pos < arrayType.length(); ++pos) {
        ViewInfo::Step step;
        step.isIndex = true;
        step.index = arrayType.ascending ? arrayType.left + pos : arrayType.left - pos;
        const int base = arrayType.indexOffset(static_cast<int>(step.index)) * arrayType.elemWidth;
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

bool Lowering::findViewByName(const EntityUnit* entityp, const std::string& name,
                              const std::string& pkg, bool converse, VType& out, int depth) {
    if (depth > 16) return false;  // An alias cycle
    const VType* typep = nullptr;
    const AliasInfo* aliasp = nullptr;
    // The view of a port is named in the entity, whose packages the parent need not import
    const ScopeSave* const scopep = entityp ? &entityScope(*entityp) : nullptr;
    const auto typeIt = (scopep ? scopep->types : m_types).find(name);
    if (typeIt && typeIt->second.viewp) typep = &typeIt->second;
    const auto aliasIt = (scopep ? scopep->aliases : m_aliases).find(name);
    if (!typep && aliasIt) aliasp = &aliasIt->second;
    if (!typep && !aliasp && !pkg.empty() && m_packagesp) {
        const auto pkgIt = m_packagesp->packages.find(pkg);
        if (pkgIt != m_packagesp->packages.end()) {
            const auto pkgTypeIt = pkgIt->second.types.find(name);
            if (pkgTypeIt != pkgIt->second.types.end() && pkgTypeIt->second.viewp) {
                typep = &pkgTypeIt->second;
            }
            const auto pkgAliasIt = pkgIt->second.aliases.find(name);
            if (pkgAliasIt != pkgIt->second.aliases.end()) aliasp = &pkgAliasIt->second;
        }
    }
    if (typep) {
        out = *typep;
        if (converse) out.viewp = std::make_shared<const ViewInfo>(typep->viewp->converse());
        return true;
    }
    if (!aliasp || !aliasp->designatorp) return false;
    // `alias slave is master'converse;` or `alias same is master;`
    const Expr* designp = aliasp->designatorp;
    bool aliasConverse = false;
    if (designp->kind == Expr::ATTR && designp->text == "converse" && designp->a) {
        aliasConverse = true;
        designp = designp->a.get();
    }
    if (designp->kind != Expr::NAME && designp->kind != Expr::SELECTED) return false;
    const std::string designPkg
        = designp->kind == Expr::SELECTED && designp->a ? designp->a->text : std::string{};
    return findViewByName(entityp, designp->text, designPkg, converse != aliasConverse, out,
                          depth + 1);
}

static PortAssoc copyPortAssoc(const PortAssoc& in) {
    PortAssoc out;
    out.flp = in.flp;
    out.formal = in.formal;
    out.formalSpelling = in.formalSpelling;
    out.formalConversion = in.formalConversion;
    out.formalConversionSpelling = in.formalConversionSpelling;
    out.conversionKeepsBits = in.conversionKeepsBits;
    out.actualUnit = in.actualUnit;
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

//! Name the positional associations after the component's declarations, and give what is left open
//! the default written there, which comes before the entity's
void Lowering::mapComponentAssocs(const Concurrent& conc) {
    m_genericAssocs.erase(&conc);
    m_portAssocs.erase(&conc);
    const auto it = m_components.find(conc.instanceName);
    if (conc.entityInstantiation || it == m_components.end()) return;
    const auto fromIt = m_objectFrom.find(conc.instanceName);
    const std::string unit = fromIt == m_objectFrom.end() ? std::string{} : fromIt->second;
    const auto map = [&](const std::vector<PortAssoc>& assocs, const auto& decls) {
        std::vector<PortAssoc> out;
        for (const PortAssoc& assoc : assocs) out.push_back(copyPortAssoc(assoc));
        size_t position = 0;
        for (const auto& decl : decls) {
            for (const auto& name : decl.names) {
                if (position < out.size() && out[position].formal.empty()) {
                    out[position].formal = name.first;
                    out[position].formalSpelling = name.second;
                }
                ++position;
                for (PortAssoc& assoc : out) {
                    if (decl.init && assoc.formal == name.first && assoc.formalPart
                        && !assoc.actual) {
                        assoc.partDefault = cloneExpr(*decl.init);
                        assoc.actualUnit = unit;
                    }
                }
                auto assocIt = std::find_if(out.begin(), out.end(), [&](const PortAssoc& assoc) {
                    return assoc.formal == name.first;
                });
                if (!decl.init
                    || (assocIt != out.end() && (assocIt->actual || assocIt->formalPart))) {
                    continue;
                }
                if (assocIt == out.end()) assocIt = out.emplace(out.end());
                assocIt->flp = conc.flp;
                assocIt->formal = name.first;
                assocIt->formalSpelling = name.second;
                assocIt->actual = cloneExpr(*decl.init);
                assocIt->actualUnit = unit;
            }
        }
        return out;
    };
    m_genericAssocs[&conc] = map(conc.genericAssociations, it->second->generics);
    m_portAssocs[&conc] = map(conc.associations, it->second->ports);
}

void Lowering::enterActualScope(const PortAssoc& assoc) {
    if (!assoc.actualUnit.empty()) restoreScope(packageScope(assoc.actualUnit));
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
    const auto isConversion = [&](const PortAssoc& assoc) {
        const Expr* const partp = assoc.formalPart.get();
        return partp && partp->kind == Expr::INDEX && partp->a->kind == Expr::NAME
               && partp->args.size() == 1 && partp->args[0]->kind == Expr::NAME
               && !spellings.count(assoc.formal) && spellings.count(partp->args[0]->text);
    };
    if (std::none_of(entityp->ports.begin(), entityp->ports.end(),
                     [](const PortDecl& port) { return port.isView; })
        && std::none_of(instanceAssocs(conc).begin(), instanceAssocs(conc).end(), isConversion)) {
        return true;
    }
    std::vector<PortAssoc> out;
    for (size_t i = 0; i < instanceAssocs(conc).size(); ++i) {
        const PortAssoc& assoc = instanceAssocs(conc)[i];
        const bool positional = assoc.formal.empty();
        if (isConversion(assoc)) {
            PortAssoc conv = copyPortAssoc(assoc);
            conv.formalConversion = assoc.formal;
            conv.formalConversionSpelling = assoc.formalSpelling;
            conv.formal = assoc.formalPart->args[0]->text;
            conv.formalSpelling = assoc.formalPart->args[0]->spelling;
            conv.formalPart.reset();
            out.push_back(std::move(conv));
            continue;
        }
        if (positional && i >= flat.size()) {
            out.push_back(copyPortAssoc(assoc));  // Reported as excess when the ports are bound
            continue;
        }
        const std::string formal = positional ? flat[i].first : assoc.formal;
        const PortDecl* declp = nullptr;
        for (const auto& entry : flat) {
            if (entry.first == formal) declp = entry.second;
        }
        if (!declp || !declp->isView) {
            out.push_back(copyPortAssoc(assoc));
            if (positional) {
                out.back().formal = formal;
                out.back().formalSpelling = spellings[formal];
            }
            continue;
        }
        VType objType;
        ViewInfo view;
        if (!findPortView(*entityp, *declp, objType, view)) return false;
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
    // An object alias is registered in declaration order: its mark may read a signal declared
    // before it, and the initializer of a later declaration may use it
    size_t nextAlias = 0;
    const auto registerAliasesBefore = [&](const FileLine* flp) {
        for (; nextAlias < arch.aliases.size(); ++nextAlias) {
            const AliasDecl& alias = arch.aliases[nextAlias];
            if (flp && alias.flp->lineno() > flp->lineno()) break;
            if (!alias.hasSignature) registerAlias(alias);
        }
    };
    for (const Decl& decl : arch.decls) {
        registerAliasesBefore(decl.flp);
        if (decl.kind == Decl::CONSTANT) {
            emitModuleConstant(decl, "");
            registerReadyDeferredTypes(arch.decls);
            // A subprogram of the architecture sees the constants declared before it
            m_moduleScope = saveScope();
            continue;
        }
        VType type;
        if (!resolveType(decl.type, type)) continue;
        if (rejectUnmodelledObject(type, decl.flp)) continue;
        for (const auto& name : decl.names) {
            if (!reserveName(name.first, name.second, decl.flp)) continue;
            AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, name.first, type.dtp};
            if (decl.kind == Decl::FILE) {
                m_modp->addStmtsp(varp);
                m_scope[name.first] = VarInfo{varp, type};
                m_variables.insert(varp);
                AstNodeStmt* const openp
                    = decl.init ? makeFileOpen(decl.flp, varp, *decl.init, decl.fileMode)
                                : nullptr;
                if (openp) m_modp->addStmtsp(new AstInitialStatic{decl.flp, openp});
                continue;
            }
            traceDeclared(varp);
            m_modp->addStmtsp(varp);
            m_scope[name.first] = VarInfo{varp, type};
            if (decl.kind == Decl::VARIABLE) m_variables.insert(varp);
            if (decl.kind == Decl::SIGNAL && !isResolvedType(type)) {
                m_designp->unresolvedSignals.insert(varp);
            }
            emitInitialValue(m_modp, varp, type, decl.init.get());
        }
    }
    finishDeferredTypes();
    registerAliasesBefore(nullptr);
}

//! Declare a constant outside a subprogram. One whose value is not static is a variable that
//! takes the value its initializer has when the declaration is elaborated (IEEE 1076-2008
//! 14.4.2.5): the declarations before it are initialized by then, and no process has run.
//! `prefix` keeps the variables of two regions apart; the architecture's have none.
void Lowering::emitModuleConstant(const Decl& decl, const std::string& prefix) {
    // The initializer's body is a statement list, so an inlined function can run a loop at
    // run time; a failure leaves statements behind, so they are dropped
    // A value that reads no object folds as before, so only a run-time one gets the sink
    const bool savedMaterialize = m_materializeLocals;
    if (decl.init && readsObject(*decl.init)) m_materializeLocals = true;
    std::vector<RuntimeConst> runtimeConsts;
    emitConstant(decl.names, decl.type, decl.init.get(), decl.flp, false, &runtimeConsts);
    m_materializeLocals = savedMaterialize;
    for (RuntimeConst& rc : runtimeConsts) {
        for (size_t i = 0; i < rc.names.size(); ++i) {
            const auto& name = rc.names[i];
            AstNodeExpr* const valuep
                = i + 1 == rc.names.size() ? rc.valuep : rc.valuep->cloneTree(false);
            if (!reserveName(name.first, name.second, rc.flp)) {
                valuep->deleteTree();
                continue;
            }
            const std::string varName
                = prefix.empty() ? name.first
                                 : prefix + std::to_string(++m_loopSeq) + "__" + name.first;
            AstVar* const varp = new AstVar{rc.flp, VVarType::VAR, varName, rc.type.dtp};
            traceDeclared(varp);
            m_modp->addStmtsp(varp);
            m_scope[name.first] = VarInfo{varp, rc.type, true};
            AstNodeExpr* const lhsp = new AstVarRef{rc.flp, varp, VAccess::WRITE};
            AstNodeStmt* const assignp
                = newVariableAssign(rc.flp, lhsp, resizeExpr(valuep, rc.type, rc.flp));
            m_modp->addStmtsp(new AstInitialStatic{rc.flp, takePendingFor(assignp)});
        }
    }
    discardPendingStmts();
    // A constant is folded away, so one that an external name may read also gets a variable
    if (!prefix.empty()) return;
    for (const auto& name : decl.names) {
        if (!m_designp->externalConstants.count(name.first) || m_scope.count(name.first)) continue;
        Expr read{Expr::NAME};
        read.flp = decl.flp;
        read.text = read.spelling = name.first;
        AstNodeExpr* const valuep = lowerExpr(read, nullptr);
        if (!valuep) continue;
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
    if (!emitPrelude(entity, arch, bindingsp)) return false;
    emitEntityDecls(entity, arch);
    emitPorts(entity, portBoundsp);
    m_actualDirection = portBoundsp
                        || std::any_of(entity.generics.begin(), entity.generics.end(),
                                       [this](const GenericDecl& gen) {
                                           const auto it = m_constTypes.find(gen.names[0].first);
                                           return !gen.type.hasRange && it != m_constTypes.end()
                                                  && it->second.isVector();
                                       });
    for (const AliasDecl& alias : entity.aliases) registerAlias(alias);
    emitArchitectureDecls(arch);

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
        if (stmtp->kind == Concurrent::ASSIGN || stmtp->kind == Concurrent::COND_ASSIGN
            || stmtp->kind == Concurrent::SEL_ASSIGN) {
            stmtp->flp->v3error("VHDL: assignment in the entity statement part.");
            continue;
        }
        emitConcurrent(*stmtp);
    }
    m_passive = savedPassive;
    for (const auto& stmtp : arch.stmts) emitConcurrent(*stmtp);
    emitDefaultValues(m_modp);
    foldInitialReads();
    // Every declaration, also one of a later block or process, is elaborated before the
    // first process runs (IEEE 1076-2008 14.7.5.2)
    for (AstNode* const runp : m_firstRuns) m_modp->addStmtsp(runp);
    m_firstRuns.clear();

    m_modp = nullptr;
    m_scope.clear();
    m_consts.clear();
    m_constValues.clear();
    m_constTypes.clear();
    m_enumConsts.clear();
    m_ambiguousLiterals.clear();
    m_ambiguousObjects.clear();
    m_objectFrom.clear();
    m_useImported.clear();
    m_ownedConsts.clear();
    m_types.clear();
    m_preConsts.clear();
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
        = {"integer",   "natural",    "positive",         "boolean",           "bit",
           "std_logic", "std_ulogic", "std_logic_vector", "std_ulogic_vector", "bit_vector",
           "unsigned",  "signed",     "u_unsigned",       "u_signed",          "time",
           "delay_length"};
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

bool Lowering::bindSubprogramGeneric(const PortAssoc& assoc, const std::string& folded,
                                     GenericBindings& bindings) {
    // The actual names a subprogram visible where the instance is declared, or one of a package
    const Expr& actual = *assoc.actual;
    const SubprogramRef* refp = nullptr;
    std::string pkgName;
    if (actual.kind == Expr::SELECTED && actual.a && packageNameOf(*actual.a, pkgName)) {
        const auto it = packageScope(pkgName).subprograms.find(actual.text);
        if (it && !it->second.empty()) refp = &it->second.back();
    } else {
        const std::vector<const SubprogramRef*> visible = visibleSubprograms(actual.text);
        if (!visible.empty()) refp = visible.back();
    }
    if (!refp) {
        unsupportedError(assoc.flp, "generic subprogram parameter actual");
        return false;
    }
    GenericBinding binding;
    binding.subp = refp->declp;
    // The child declares it as its generic, and the body keeps the scope of its declaration
    SubprogramRef& generic = m_genericActuals[folded];
    generic = *refp;
    generic.part = -1;
    generic.imported = false;
    generic.ownSpec = false;
    bindings[folded] = binding;
    return true;
}

bool Lowering::bindRealGeneric(const PortAssoc& assoc, const std::string& folded,
                               GenericBindings& bindings) {
    // A real generic is an elaboration-time value, like a real constant
    GenericBinding binding;
    VType type;
    type.kind = VType::REAL;
    type.typeName = "real";
    if (!valueConforms(type, *assoc.actual, "generic actual")) return false;
    if (!evalReal(*assoc.actual, binding.realValue)) {
        unsupportedError(assoc.flp, "real generic actual");
        return false;
    }
    binding.isReal = true;
    bindings[folded] = binding;
    return true;
}

bool Lowering::bindStringGeneric(const InstanceGeneric& item, const PortAssoc& assoc,
                                 GenericBindings& bindings) {
    const Expr* const actualp = assoc.actual.get();
    std::string stringValue;
    bool found = false;
    if (actualp->kind == Expr::STRING_LIT || actualp->kind == Expr::BITS_LIT) {
        // A string of logic characters parses as a bit-string literal, e.g.
        // `InitString_g => ""` or `Mode_g => "1100"`
        stringValue = actualp->spelling;
        found = true;
    } else if (actualp->kind == Expr::NAME) {
        // A string generic passed on from the enclosing unit, so its text
        // comes from that unit's generic
        found = stringConstText(actualp->text, stringValue);
    }
    if (!found) {
        unsupportedError(actualp->flp, "string generic actual");
        return false;
    }
    GenericBinding binding;
    binding.isString = true;
    binding.stringValue = stringValue;
    bindings[item.folded] = binding;
    return true;
}

//! Bind a generic whose value is an integer or a typed static expression
bool Lowering::bindValueGeneric(const Concurrent& conc, const EntityUnit& entity,
                                const InstanceGeneric& item, const PortAssoc& assoc,
                                GenericBindings& bindings) {
    FileLine* const flp = conc.flp;
    const GenericDecl& gen = *item.declp;
    VType declared;
    bool haveType = false;
    const bool unconstrained = unconstrainedVectorSpec(gen.type);
    if (!unconstrained) {
        // The declared type resolves in the entity's scope, where the generics that
        // precede this one already carry the value bound at this instance
        const ScopeGuard guard{*this};
        restoreScope(entityScope(entity));
        registerGenerics(entity.generics, &bindings, true);
        haveType = (isBuiltinGenericMark(gen.type.mark) || m_types.count(gen.type.mark))
                   && resolveType(gen.type, declared);
    }
    if (unconstrained) {
        // An unconstrained vector generic takes its bounds from the actual, as a
        // port of that type does
        AstNodeExpr* const valuep = lowerExpr(*assoc.actual, nullptr);
        if (valuep) {
            declared = typeOfDType(valuep->dtypep());
            valuep->deleteTree();
            haveType = declared.isVector();
        }
    } else {
        if (haveType && declared.isVector() && declared.width <= 0) {
            // A declared unconstrained array generic takes its bounds from the actual,
            // as a predefined vector one does: poc's `TAPS : natural_vector` is an
            // aggregate like `(1, 3, 5)` that names its own index range. Only the
            // bounds come from the actual; the element type stays the declared one.
            if (assoc.actual->kind == Expr::AGG_POSITIONAL
                || assoc.actual->kind == Expr::AGG_NAMED) {
                constrainAggregateType(*assoc.actual, declared);
            } else {
                AstNodeExpr* const valuep = lowerExpr(*assoc.actual, nullptr);
                if (valuep) {
                    constrainType(flp, declared, typeOfLowered(*assoc.actual, valuep));
                    valuep->deleteTree();
                }
            }
            haveType = declared.dtp;
        }
    }
    if (!haveType && isBuiltinGenericMark(gen.type.mark)) {
        unsupportedError(gen.flp, "generic of type '" + gen.type.mark + "'");
        return false;
    }
    if (!haveType) {
        unsupportedError(assoc.flp, "generic of type '" + gen.type.mark + "'");
        return false;
    }
    if (!valueConforms(declared, *assoc.actual, "generic actual")) return false;
    GenericBinding binding;
    if (declared.isVector()) {
        binding.valueType = declared;
        binding.hasValueType = true;
    }
    bool bound = false;
    if (declared.isInt()) {
        bound = evalInt(*assoc.actual, binding.intValue);
        binding.isInt = bound;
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
            binding.valuep = foldedp;
            bound = true;
        } else {
            if (valuep) valuep->deleteTree();
            if (!V3Error::errorCount()) {
                unsupportedError(assoc.flp, "generic actual that is not static");
            }
            return false;
        }
    }
    bindings[item.folded] = binding;
    return true;
}

bool Lowering::bindOneGeneric(const Concurrent& conc, const EntityUnit& entity,
                              const InstanceGeneric& item, const PortAssoc* assocp,
                              GenericBindings& bindings) {
    const GenericDecl& gen = *item.declp;
    if (!assocp || (gen.init && !assocp->actual)) {
        if (!gen.init) {
            conc.flp->v3error("VHDL: generic '" + item.spelling + "' of entity '" + entity.spelling
                              + "' has no default value and no association.");
            return false;
        }
        return true;
    }
    if (!assocp->actual) {
        assocp->flp->v3error("VHDL: 'open' is not allowed on a generic association.");
        return false;
    }
    const ScopeGuard guard{*this};
    enterActualScope(*assocp);
    if (gen.isType) return bindTypeGeneric(*assocp, item.folded, bindings);
    if (gen.isSubprogram) return bindSubprogramGeneric(*assocp, item.folded, bindings);
    if (gen.type.mark == "real") return bindRealGeneric(*assocp, item.folded, bindings);
    if (gen.type.mark == "string") return bindStringGeneric(item, *assocp, bindings);
    return bindValueGeneric(conc, entity, item, *assocp, bindings);
}

//! Bind every generic of the entity against the instance's generic associations
bool Lowering::bindInstanceGenerics(const Concurrent& conc, const EntityUnit& entity,
                                    GenericBindings& bindings) {
    FileLine* const flp = conc.flp;
    std::vector<InstanceGeneric> items;
    for (const GenericDecl& gen : entity.generics) {
        for (const auto& name : gen.names) items.push_back({&gen, name.first, name.second});
    }
    const auto mappedIt = m_genericAssocs.find(&conc);
    const std::vector<PortAssoc>& assocs
        = mappedIt == m_genericAssocs.end() ? conc.genericAssociations : mappedIt->second;
    // Positional associations come first and fill the generics in order; named ones follow
    const size_t positionalCount = static_cast<size_t>(
        std::count_if(assocs.begin(), assocs.end(),
                      [](const PortAssoc& assoc) { return assoc.formal.empty(); }));
    if (positionalCount > items.size()) {
        flp->v3error("VHDL: instance of '" + entity.spelling
                     + "' binds more generics than the entity has.");
        return false;
    }
    std::set<std::string> whole;  // Generics associated as a whole
    for (const PortAssoc& assoc : assocs) {
        if (assoc.formal.empty()) continue;
        const auto itemIt
            = std::find_if(items.begin(), items.end(), [&](const InstanceGeneric& item) {
                  return item.folded == assoc.formal;
              });
        if (itemIt == items.end()) {
            assoc.flp->v3error("VHDL: entity '" + entity.spelling + "' has no generic '"
                               + assoc.formalSpelling + "'.");
            return false;
        }
        if (static_cast<size_t>(itemIt - items.begin()) < positionalCount
            || (!assoc.formalPart && !whole.insert(assoc.formal).second)) {
            assoc.flp->v3error("VHDL: generic '" + assoc.formalSpelling
                               + "' is associated more than once (IEEE 1076-2008 6.5.7.1).");
            return false;
        }
    }
    for (size_t k = 0; k < items.size(); ++k) {
        const PortAssoc* assocp = nullptr;
        if (k < positionalCount) {
            assocp = &assocs[k];
        } else {
            for (const PortAssoc& assoc : assocs) {
                if (assoc.formal == items[k].folded) assocp = &assoc;
            }
        }
        if (!bindOneGeneric(conc, entity, items[k], assocp, bindings)) {
            freeGenericBindings(bindings);
            return false;
        }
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
        return basep;  // m_instanceBindings is already empty
    }
    SpecKey key;
    key.entity = entity.name;
    // portPart is kept separate so a coverage test can distinguish port specializations
    if (!portBounds.empty()) {
        key.portPart += "|ports";
        for (const auto& entry : portBounds) {
            key.portPart += "|" + entry.first + "=" + entry.second->shapeText();
        }
    }
    key.arch = archp->name;
    for (const auto& entry : bindings) {
        key.genericPart += "|" + entry.first + "=";
        if (entry.second.isType) {
            const VType& type = entry.second.typeValue;
            key.genericPart += std::to_string(static_cast<int>(type.kind)) + ":"
                               + std::to_string(type.width) + ":" + std::to_string(type.left) + ":"
                               + std::to_string(type.right) + ":"
                               + (type.ascending ? "to" : "downto") + ":"
                               + std::to_string(static_cast<int>(type.signing));
        } else if (entry.second.isInt) {
            key.genericPart += std::to_string(entry.second.intValue);
        } else if (entry.second.isString) {
            key.genericPart += entry.second.stringValue;
        } else if (entry.second.isReal) {
            // A real is an elaboration-time value with no constant node; the shortest
            // representation that round-trips keeps distinct values apart
            char text[40];
            VL_SNPRINTF(text, sizeof(text), "%.17g", entry.second.realValue);
            key.genericPart += text;
        } else if (entry.second.subp) {
            // Unique per actual subprogram declaration within this run. The instances of a
            // package share theirs, and one that no package declares may read other
            // constants in each unit or generate iteration.
            const SubprogramRef& ref = m_genericActuals.at(entry.first);
            key.genericPart += "subp:" + std::to_string(reinterpret_cast<uintptr_t>(ref.declp))
                               + ":" + ref.unit;
            if (ref.scopep) {
                const ScopeSave& scope = *ref.scopep;
                for (const size_t identity : {scope.consts.identity(), scope.realConsts.identity(),
                                              scope.constValues.identity(), scope.types.identity(),
                                              scope.subprograms.identity()}) {
                    key.genericPart += ":" + std::to_string(identity);
                }
            }
        } else {
            key.genericPart += entry.second.valuep->num().ascii(false);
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
    AstModule* const specp
        = new AstModule{entity.flp, entity.name + "__Vspec" + std::to_string(++m_designp->specSeq),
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
    TypeSpec spec;
    spec.flp = actual.flp;
    if (actual.kind == Expr::NAME) {
        spec.mark = actual.text;
        return resolveType(spec, out);
    }
    if ((actual.kind == Expr::SLICE || actual.kind == Expr::INDEX) && actual.a
        && actual.a->kind == Expr::NAME) {
        spec.mark = actual.a->text;
        if (actual.kind != Expr::SLICE || !actual.b || !actual.c) return false;
        spec.hasRange = true;
        spec.ascending = actual.text == "to";
        spec.left = cloneExpr(*actual.b);
        spec.right = cloneExpr(*actual.c);
        return resolveType(spec, out);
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
    if (!type.dtp && (!specp || (!specp->hasRange && specp->constraintMark.empty()))) {
        return false;
    }
    return !type.elemp || constrainsType(*type.elemp, levels, level + 1);
}

bool Lowering::unconstrainedPort(const EntityUnit& entity, const PortDecl& port) const {
    VType base;
    if (!port.type.objectName.empty() || !formalType(port.type, base, &entityScope(entity))) {
        return false;
    }
    std::vector<const TypeSpec*> levels{&port.type};
    for (const TypeSpec& element : port.type.indexConstraints) levels.push_back(&element);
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
        const int last = from.width / type.elemWidth - 1;
        type.ascending = type.indexAscending;
        type.left = type.indexLeft;
        type.right = type.left + (type.ascending ? last : -last);
    } else if (!type.dtp) {
        type.left = from.left;
        type.right = from.right;
        type.ascending = from.ascending;
    }
    type.width = type.elemWidth * type.length();
    type.dtp = type.kind == VType::ARRAY ? findVectorWidth(flp, type.kwd, type.signing, type.width)
                                         : findVector(flp, type.kwd, type.signing, type.left,
                                                      type.right, type.ascending);
}

bool Lowering::derivePortType(const EntityUnit& entity, const Concurrent& conc,
                              const PortDecl& port, VType& out) {
    const std::string& portName = port.names.front().first;
    int targetIndex = -1;
    int index = 0;
    for (const PortDecl& candidate : entity.ports) {
        for (const auto& name : candidate.names) {
            if (name.first == portName) targetIndex = index;
            ++index;
        }
    }
    std::vector<const PortAssoc*> assocs;
    for (size_t i = 0; i < instanceAssocs(conc).size(); ++i) {
        const PortAssoc& assoc = instanceAssocs(conc)[i];
        if (assoc.formal.empty() ? static_cast<int>(i) == targetIndex : assoc.formal == portName) {
            assocs.push_back(&assoc);
        }
    }
    VType base;
    formalType(port.type, base, &entityScope(entity));
    const auto valueType = [&](const Expr& value, const VType& openType, VType& type) {
        type = openType;
        sizeAggregateType(value, type);
        return type.isConstrained() || typeOfOperand(value, nullptr, type);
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
        const ScopeGuard guard{*this};
        enterActualScope(*assocs[0]);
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
                levelp->left = static_cast<int>(left);
                levelp->right = static_cast<int>(right);
                levelp->ascending = ascending;
            } else if (levelp->ascending != ascending) {
                unsupportedError(assocp->flp, "mixed directions on an unconstrained port");
                return false;
            } else {
                const auto outer = [&](int64_t lhs, int64_t rhs, bool least) {
                    return static_cast<int>(least ? std::min(lhs, rhs) : std::max(lhs, rhs));
                };
                levelp->left = outer(levelp->left, left, ascending);
                levelp->right = outer(levelp->right, right, !ascending);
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
    if (modIt == m_modulesp->end()) {
        flp->v3error("Cannot find VHDL entity '" + conc.instanceName + "' for instance '"
                         + conc.instanceLabel + "'\n"
                     << flp->warnMore()
                     << "... VHDL instantiates only entities analyzed with it; a SystemVerilog"
                        " module must be instantiated from an SV top, with this hierarchy built"
                        " by --lib-create.");
        return false;
    }
    modp = modIt->second;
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
    const auto componentIt = m_components.find(conc.instanceName);
    if (componentIt == m_components.end()) return true;
    const ComponentDecl& component = *componentIt->second;
    const auto sameBase = [](const TypeSpec& lhs, const TypeSpec& rhs) {
        return lhs.pkg == rhs.pkg && lhs.mark == rhs.mark && lhs.objectName == rhs.objectName
               && lhs.elementMark == rhs.elementMark;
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
            if (componentPorts.count(name.first) || port.dir != PortMode::IN || port.init) {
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
            // A generic the component omits takes its default value
            if (componentGenerics.count(entry.first) || generic.init) continue;
            entity.flp->v3error("VHDL: entity '" + entity.spelling + "' has generic '"
                                + entry.first + "', which component '" + component.spelling
                                + "' does not declare.");
            ok = false;
        }
    }
    for (const PortAssoc& assoc : instanceAssocs(conc)) {
        if (componentPorts.count(assoc.formal)) continue;
        assoc.flp->v3error("VHDL: component '" + component.spelling + "' has no port "
                           + (assoc.formal.empty() ? "for a positional association"
                                                   : "'" + assoc.formalSpelling + "'")
                           + ".");
        ok = false;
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
            if (port.isView || !unconstrainedPort(*entityp, port)) continue;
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

//! Collect the module's ports in pin order and reject excess positional associations
bool Lowering::collectInstancePorts(const Concurrent& conc, AstModule* modp,
                                    std::vector<AstVar*>& ports) {
    FileLine* const flp = conc.flp;
    for (AstNode* const itemp : modp->stmtspList()) {
        AstVar* const varp = VN_CAST(itemp, Var);
        if (varp && varp->isIO()) ports.push_back(varp);
    }
    std::sort(ports.begin(), ports.end(),
              [](const AstVar* lp, const AstVar* rp) { return lp->pinNum() < rp->pinNum(); });
    // Associations without a formal name are positional: they map to the next port
    const size_t positionalCount = static_cast<size_t>(
        std::count_if(instanceAssocs(conc).begin(), instanceAssocs(conc).end(),
                      [](const PortAssoc& assoc) { return assoc.formal.empty(); }));
    if (positionalCount > ports.size()) {
        flp->v3error("VHDL: instance of '" + conc.instanceName
                     + "' associates more ports than "
                       "the entity has.");
        return false;
    }
    return true;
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
        // The default is written in the entity's scope, so its packages are visible
        // there even when the instance does not import them, and its generics carry
        // the values this instance binds
        bool conforms = false;
        AstNodeExpr* defaultp = nullptr;
        {
            const ScopeGuard guard{*this};
            restoreScope(entityScope(*entityp));
            registerGenerics(entityp->generics, &m_instanceBindings, true);
            conforms = valueConforms(aggType, *port.init, "port default");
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

//! Bind a whole port to one actual, or take its declared default for `open`
bool Lowering::bindWholePort(InstancePortBind& ctx, AstVar* portp, const PortAssoc& assoc,
                             const VType& aggType, const VType& portType, AstNodeExpr*& actualp) {
    FileLine* const flp = ctx.conc.flp;
    // The whole port connects to one actual; an `open` association leaves
    // it unconnected, so an input takes its declared default
    if (assoc.actual) {
        // IEEE 1076-2008 6.5.7.1: the actual must conform to the formal's
        // type. A scalar of another base type is a user error, not a resize.
        const ScopeGuard guard{*this};
        enterActualScope(assoc);
        if (!valueConforms(aggType, *assoc.actual, "port actual")) return false;
        const bool driven = portp->direction().isOutput() || portp->direction().isInout();
        AstNodeExpr* valuep
            = driven ? lowerDesignator(*assoc.actual, true) : lowerExpr(*assoc.actual, &aggType);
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
            m_modp->addStmtsp(new AstAlways{flp, VAlwaysKwd::CONT_ASSIGN, nullptr, assignp});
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
    const auto declaredIt = m_designp->portTypes.find(portp);
    const std::string name = "__Vconv_" + std::to_string(++m_loopSeq);
    AstVar* const tempp = new AstVar{assoc.flp, VVarType::VAR, name, portp->dtypep()};
    m_modp->addStmtsp(tempp);
    auto assignp = std::make_unique<Concurrent>(Concurrent::ASSIGN);
    assignp->flp = assoc.flp;
    assignp->target = cloneExpr(*assoc.actual);
    assignp->value = std::make_unique<Expr>(Expr::INDEX);
    assignp->value->flp = assoc.flp;
    assignp->value->a = std::make_unique<Expr>(Expr::NAME);
    assignp->value->a->flp = assoc.flp;
    assignp->value->a->text = assoc.formalConversion;
    assignp->value->a->spelling = assoc.formalConversionSpelling;
    ExprP argp = std::make_unique<Expr>(Expr::NAME);
    argp->flp = assoc.flp;
    argp->text = name;
    argp->spelling = name;
    assignp->value->args.push_back(std::move(argp));
    const VType& type = declaredIt != m_designp->portTypes.end() ? *declaredIt->second : portType;
    ctx.conversions.emplace_back(std::move(assignp), VarInfo{tempp, type});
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
        if (!fieldp) {
            assoc.flp->v3error("VHDL: port " + portp->prettyNameQ() + " has no element '"
                               + part.spelling + "'.");
            return false;
        }
        lsb += fieldp->offset;
        const VTypeP fieldTypep = fieldp->type;
        type = *fieldTypep;
        return true;
    }
    const bool slice = part.kind == Expr::SLICE;
    for (size_t k = 0; k < (slice ? 1 : part.args.size()); ++k) {
        int64_t left = 0;
        int64_t right = 0;
        if (!type.isVector() || (!slice && part.kind != Expr::INDEX)) {
            assoc.flp->v3error("VHDL: index of an element of port " + portp->prettyNameQ()
                               + " that is not an array.");
            return false;
        }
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
            elem.left = static_cast<int>(left);
            elem.right = static_cast<int>(right);
            elem.ascending = ascending;
            elem.width = elem.elemWidth * elem.length();
            elem.dtp = findVectorWidth(assoc.flp, elem.kwd, elem.signing, elem.width);
        }
        const int offsetLeft = type.indexOffset(static_cast<int>(left));
        const int offsetRight = type.indexOffset(static_cast<int>(right));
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
        if (!assocp->formalConversion.empty()) {
            VType converted = unconstrainedVectorType(assocp->formalConversion);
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
    for (const Connection& connection : connections) {
        const PortAssoc& assoc = *connection.assocp;
        const VType& type = connection.type;
        AstNodeExpr* valuep = nullptr;
        if (assoc.actual) {
            if (!valueConforms(type, *assoc.actual, "port actual", false)) return false;
            valuep
                = drives ? lowerDesignator(*assoc.actual, true) : lowerExpr(*assoc.actual, &type);
            if (!valuep) return false;
            if (valueWidth(valuep) != type.width) {
                assoc.flp->v3error("VHDL: actual of a part of port " + portp->prettyNameQ()
                                   + " does not have the part's length (IEEE 1076-2008 14.3.5).");
                valuep->deleteTree();
                return false;
            }
            valuep = resizeExpr(valuep, type, flp);
        } else if (tempVarp) {
            continue;
        } else if (assoc.partDefault) {
            const ScopeGuard guard{*this};
            enterActualScope(assoc);
            AstNodeExpr* const defp = lowerValue(*assoc.partDefault, portType, "port default");
            if (!defp) return false;
            valuep = new AstSel{flp, defp, connection.lsb, type.width};
        } else if (AstNodeExpr* const defp = instanceDeclaredDefault(
                       ctx.conc, ctx.entityp, portp, portType, portType, ctx.defaultError)) {
            // An open input element keeps the port's default, unknown without one
            valuep = new AstSel{flp, defp, connection.lsb, type.width};
        } else if (ctx.defaultError) {
            return false;
        } else if (portType.kind == VType::RECORD) {
            unsupportedError(assoc.flp, "open record-member port association");
            return false;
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
        if (headp) {
            m_modp->addStmtsp(new AstAlways{flp, VAlwaysKwd::CONT_ASSIGN, nullptr, headp});
        }
        actualp = new AstVarRef{flp, tempVarp, VAccess::WRITE};
    }
    if (actualp) actualp->dtypep(portp->dtypep());
    return true;
}

//! Bind one port's associations and append the resulting pin
bool Lowering::bindInstancePort(InstancePortBind& ctx, AstVar* portp, size_t portIndex,
                                AstPin*& pinsp) {
    const Concurrent& conc = ctx.conc;
    FileLine* const flp = conc.flp;
    std::vector<const PortAssoc*> assocs;
    {
        // A positional association belongs to the port at its position; the named ones
        // that follow it name their port
        for (size_t i = 0; i < instanceAssocs(conc).size(); ++i) {
            const PortAssoc& assoc = instanceAssocs(conc)[i];
            if (assoc.formal.empty() ? i == portIndex : assoc.formal == portp->name()) {
                assocs.push_back(&assoc);
            }
        }
        // A whole port may be associated once; only a part of it (a slice or a record
        // element) may be associated alongside another part
        if (assocs.size() > 1
            && std::any_of(assocs.begin(), assocs.end(),
                           [](const PortAssoc* assocp) { return !assocp->formalPart; })) {
            flp->v3error("VHDL: port '" + assocs.front()->formalSpelling
                         + "' is associated more than once.");
            return false;
        }
    }
    // The data type of a port is a flat vector, so its actual conforms to the declared type, with
    // the index ranges this instance fixed. The port of a view element only has a data type.
    VType portType;
    if (!enumTypeOfDType(portp->dtypep(), portType)) portType = typeOfDType(portp->dtypep());
    const auto declaredIt = m_designp->portTypes.find(portp);
    const VType& declaredType
        = declaredIt != m_designp->portTypes.end() ? *declaredIt->second : portType;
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
        } else if (!assocs.front()->formalConversion.empty()
                   && (!assocs.front()->conversionKeepsBits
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
    std::vector<AstVar*> ports;
    if (!collectInstancePorts(conc, modp, ports)) return nullptr;
    InstancePortBind ctx{conc, entityp, false, {}};
    AstPin* pinsp = nullptr;
    for (size_t portIndex = 0; portIndex < ports.size(); ++portIndex) {
        if (!bindInstancePort(ctx, ports[portIndex], portIndex, pinsp)) return nullptr;
    }
    {
        for (const PortAssoc& assoc : instanceAssocs(conc)) {
            if (assoc.formal.empty()) continue;
            const bool known = std::any_of(ports.begin(), ports.end(), [&](const AstVar* portp) {
                return portp->name() == assoc.formal;
            });
            // An entity without an architecture, itself reported, got no ports
            if (!known && m_designp->archs.count(conc.instanceName)) {
                flp->v3error("VHDL: entity '" + conc.instanceName + "' has no port '"
                             + assoc.formalSpelling + "'.");
            }
        }
    }
    for (const auto& conversion : ctx.conversions) {
        const ScopeGuard guard{*this};
        m_scope[conversion.first->value->args.front()->text] = conversion.second;
        emitConcurrentAssign(*conversion.first);
    }
    // Blocks are flattened into the module, so two of them may repeat a label
    std::string cellName = conc.instanceLabel + m_genSuffix;
    // A block's label may also be that of a signal outside it
    if (m_scope.count(cellName) || !m_cellNames.insert(cellName).second) {
        cellName += "__blk" + std::to_string(++m_genSeq);
    }
    AstCell* const cellp = new AstCell{flp, flp, cellName, modp->name(), pinsp, nullptr, nullptr};
    freeInstanceBindings();
    return cellp;
}

void Lowering::hideOuterNames(const Decl& decl, std::set<std::string>& declared) {
    for (const auto& name : decl.names) {
        if (declared.insert(name.first).second) hideOuterName(name.first);
    }
}

//! Register the types and subprograms of a nested part. They come ahead of the part's
//! constants, so they, the literals and a constant that a type depends on hide their outer
//! homographs ahead too
void Lowering::emitLocalTypes(LocalPart& part, const std::vector<Decl>& decls,
                              const std::vector<TypeDecl>& types,
                              const std::vector<SubprogramDecl>& subprograms,
                              std::set<std::string>& declared) {
    for (const TypeDecl& type : types) {
        if (declared.insert(type.name).second) hideOuterName(type.name);
        for (const auto& literal : type.literals) {
            if (declared.insert(literal.first).second) eraseObject(literal.first);
        }
    }
    std::set<std::string> callable;  // A subprogram a type calls may read any of the constants
    for (const SubprogramDecl& subp : subprograms) callable.insert(subp.name);
    for (const Decl& decl : decls) {
        if (decl.kind != Decl::CONSTANT) continue;
        std::set<std::string> names;
        for (const auto& name : decl.names) names.insert(name.first);
        const bool typed = std::any_of(types.begin(), types.end(), [&](const TypeDecl& type) {
            return decl.flp->lineno() <= type.flp->lineno()
                   && (typeDeclNamesAny(type, names) || typeDeclNamesAny(type, callable));
        });
        if (!typed) continue;
        const bool readEarlier = std::any_of(decls.begin(), decls.end(), [&](const Decl& other) {
            return &other < &decl && other.init && exprNamesAny(*other.init, names);
        });
        if (readEarlier) {
            unsupportedError(decl.flp, "constant that an earlier declaration reads and a type "
                                       "names, with an outer constant of its name");
        }
        hideOuterNames(decl, declared);
    }
    // A type or subtype in the same declarative part may name a constant declared there
    preScanIntConstants(decls);
    registerSubprograms(subprograms, -1, part.index());
    part.declared();
    registerTypes(types, decls);
}

//! Declare what a block or generate declares
void Lowering::emitLocalDecls(LocalPart& part, const LocalDecls& items, const char* prefix,
                              std::set<std::string> declared) {
    importUses(items.uses);
    emitLocalTypes(part, items.decls, items.types, items.subprograms, declared);
    for (const AliasDecl& alias : items.aliases) {
        if (!alias.hasSignature && declared.insert(alias.name).second) hideOuterName(alias.name);
        registerAlias(alias);
    }
    registerComponents(items.components);
    part.declared();
    for (const Decl& decl : items.decls) {
        hideOuterNames(decl, declared);
        if (decl.kind == Decl::CONSTANT) {
            emitModuleConstant(decl, prefix);
            part.declared();
            continue;
        }
        VType type;
        if (!resolveType(decl.type, type)) continue;
        if (rejectUnmodelledObject(type, decl.flp)) continue;
        for (const auto& name : decl.names) {
            if (!reserveName(name.first, name.second, decl.flp)) continue;
            const std::string mangled
                = std::string{prefix} + std::to_string(++m_loopSeq) + "__" + name.first;
            AstVar* const varp = new AstVar{decl.flp, VVarType::VAR, mangled, type.dtp};
            traceDeclared(varp);
            m_modp->addStmtsp(varp);
            m_scope[name.first] = VarInfo{varp, type};
            if (decl.kind == Decl::VARIABLE) m_variables.insert(varp);
            emitInitialValue(m_modp, varp, type, decl.init.get());
        }
    }
    finishDeferredTypes();
    part.declared();
}

//! The association of a block's generic or port at `position` in its clause, or the named
//! one for `folded`. Positional associations come first, so the k-th one is at position k.
static const PortAssoc* blockAssocFor(const std::vector<PortAssoc>& assocs, size_t position,
                                      const std::string& folded) {
    size_t positionalSeen = 0;
    for (const PortAssoc& assoc : assocs) {
        if (assoc.formal.empty()) {
            if (positionalSeen++ == position) return &assoc;
        } else if (assoc.formal == folded) {
            return &assoc;
        }
    }
    return nullptr;
}

//! Whether a block's associations bind only names it declares: `declared` names, of which
//! `namedMatched` are named by an association
static bool blockAssocsDeclared(const std::vector<PortAssoc>& assocs, size_t declared,
                                size_t namedMatched) {
    const size_t positionalCount = static_cast<size_t>(
        std::count_if(assocs.begin(), assocs.end(),
                      [](const PortAssoc& assoc) { return assoc.formal.empty(); }));
    return positionalCount <= declared && namedMatched == assocs.size() - positionalCount;
}

bool Lowering::bindBlockGenericActuals(const Concurrent& conc,
                                       std::map<std::string, int64_t>& values) {
    size_t position = 0;
    size_t namedMatched = 0;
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
            const PortAssoc* const assocp
                = blockAssocFor(conc.genericAssociations, position++, name.first);
            if (!assocp) continue;
            if (!assocp->formal.empty()) ++namedMatched;
            if (!assocp->actual) {
                assocp->flp->v3error("VHDL: 'open' is not allowed on a generic association.");
                return false;
            }
            if (!valueConforms(declared, *assocp->actual, "generic actual")) return false;
            int64_t value = 0;
            if (!evalInt(*assocp->actual, value)) {
                // Lowering reports a name that is not declared, and returns nothing for it
                if (AstNodeExpr* const lowp = lowerExpr(*assocp->actual, &declared)) {
                    lowp->deleteTree();
                    unsupportedError(assocp->flp, "block generic actual that is not static");
                }
                return false;
            }
            values[name.first] = value;
        }
    }
    if (!blockAssocsDeclared(conc.genericAssociations, position, namedMatched)) {
        conc.flp->v3error("VHDL: block binds a generic that it does not declare.");
        return false;
    }
    return true;
}

void Lowering::hideOuterName(const std::string& folded) {
    eraseObject(folded);
    m_enumConsts.erase(folded);
    m_ambiguousLiterals.erase(folded);
    m_subprograms.erase(folded);
    m_imported.erase(folded);
}

bool Lowering::declareBlockGenerics(const Concurrent& conc,
                                    const std::map<std::string, int64_t>& values) {
    for (const GenericDecl& gen : conc.generics) {
        VType declared;
        resolveType(gen.type, declared);  // Known to be an integer type
        for (const auto& name : gen.names) {
            int64_t value = 0;
            const auto valueIt = values.find(name.first);
            if (valueIt != values.end()) {
                value = valueIt->second;
            } else if (!gen.init) {
                gen.flp->v3error("VHDL: generic '" + name.second
                                 + "' of block has no default value and no association.");
                return false;
            } else if (!evalInt(*gen.init, value)) {
                unsupportedError(gen.flp, "block generic default that is not static");
                return false;
            }
            hideOuterName(name.first);
            m_consts[name.first] = value;
            m_constTypes[name.first] = declared;
        }
    }
    return true;
}

//! A port whose subtype has a written range, or names a constrained subtype, has that index
//! range, so its actual must have the same length and range. An unconstrained port takes the
//! actual's bounds, and is not checked here.
bool Lowering::matchBlockPortRange(const PortDecl& port, const std::string& spelling,
                                   const VType& actual) {
    const auto namedIt = m_types.find(port.type.mark);
    const bool named = namedIt != m_types.end() && !namedIt->second.unconstrainedBase;
    if (!port.type.hasRange && port.type.constraintMark.empty() && !named) return true;
    VType portType;
    if (!resolveType(port.type, portType)) return false;
    if (portType.kind != VType::VECTOR && portType.kind != VType::ARRAY) return true;
    if (portType.length() != actual.length()) {
        port.flp->v3error("VHDL: block port '" + spelling
                          + "' does not have the length of its actual.");
        return false;
    }
    if (portType.left != actual.left || portType.right != actual.right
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
    std::vector<std::pair<std::string, VarInfo>> ports;
    size_t position = 0;
    size_t namedMatched = 0;
    for (const PortDecl& port : conc.ports) {
        if (port.isView) {
            unsupportedError(port.flp, "block view port");
            return false;
        }
        for (const auto& name : port.names) {
            const PortAssoc* const assocp
                = blockAssocFor(conc.associations, position++, name.first);
            if (!assocp || !assocp->actual) {
                unsupportedError(port.flp, "block port '" + name.second + "' without an actual");
                return false;
            }
            if (!assocp->formal.empty()) ++namedMatched;
            const Expr& actual = *assocp->actual;
            if (actual.kind != Expr::NAME || assocp->formalPart) {
                unsupportedError(assocp->flp, "block port map that is not a whole signal");
                return false;
            }
            const auto signalIt = m_scope.find(actual.text);
            if (!signalIt) {
                unsupportedError(assocp->flp, "block port map actual that is not a signal");
                return false;
            }
            if (!matchBlockPortRange(port, name.second, signalIt->second.type)) return false;
            ports.emplace_back(name.first, signalIt->second);
        }
    }
    if (!blockAssocsDeclared(conc.associations, position, namedMatched)) {
        conc.flp->v3error("VHDL: block binds a port that it does not declare.");
        return false;
    }
    // The port is the actual itself, so it needs no driver and no delta cycle of its own
    for (const auto& port : ports) {
        hideOuterName(port.first);
        m_scope[port.first] = port.second;
    }
    return true;
}

void Lowering::emitConcurrent(const Concurrent& conc) {
    const Concurrent& stmt = conc;
    if (stmt.kind == Concurrent::ASSERT) {
        // A concurrent assertion reports on every evaluation, and failure ends the run
        const bool savedMaterialize = m_materializeLocals;
        m_materializeLocals = true;
        AstNodeStmt* const assertp = takePendingFor(assertBody(
            stmt.flp, *stmt.target, stmt.value.get(), stmt.severity, stmt.severityExpr.get()));
        m_materializeLocals = savedMaterialize;
        if (assertp)
            m_modp->addStmtsp(new AstAlways{stmt.flp, VAlwaysKwd::CONT_ASSIGN, nullptr, assertp});
        return;
    }
    if (stmt.kind == Concurrent::CALL) {
        // A concurrent procedure call is one combinational process: its locals are
        // intermediates and the signal actuals are driven continuously
        ++m_concurrentProc;
        AstNodeStmt* const callp = lowerProcedureCall(*stmt.value, true);
        --m_concurrentProc;
        if (callp) {
            AstAlways* const alwaysp
                = new AstAlways{stmt.flp, VAlwaysKwd::CONT_ASSIGN, nullptr, callp};
            m_modp->addStmtsp(alwaysp);
            m_concurrentCalls.insert(alwaysp);
        }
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
        for (const GenBranch& branch : stmt.branches) {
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
        std::map<std::string, int64_t> genericValues;
        if (!bindBlockGenericActuals(stmt, genericValues)) return;
        // A block's declarative items are visible to its statements only
        LocalPart part{*this};
        if (!declareBlockGenerics(stmt, genericValues) || !bindBlockPorts(stmt)) return;
        std::set<std::string> declared;
        for (const GenericDecl& gen : stmt.generics) {
            for (const auto& name : gen.names) declared.insert(name.first);
        }
        for (const PortDecl& port : stmt.ports) {
            for (const auto& name : port.names) declared.insert(name.first);
        }
        emitLocalDecls(part, stmt, "__Vblk_", declared);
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

void Lowering::emitGenerateFor(const Concurrent& stmt) {
    // A generate loop is unrolled with its parameter bound as a constant
    int64_t left = 0;
    int64_t right = 0;
    bool up = stmt.rangeAscending;
    // `for i in obj'range generate` iterates the object's own bounds, which come from
    // its type just as a `prefix'range` slice does
    const Expr* const rangep
        = !stmt.hi && stmt.lo && stmt.lo->kind == Expr::ATTR
                  && (stmt.lo->text == "range" || stmt.lo->text == "reverse_range")
              ? stmt.lo.get()
              : nullptr;
    if (!stmt.hi && stmt.lo && discreteTypeRange(*stmt.lo, left, right, up)) {
        // `for i in <type mark> generate` or `<type mark>'range`
    } else if (rangep) {
        if (!rangep->a || rangep->a->kind != Expr::NAME) {
            unsupportedError(stmt.flp, "generate over 'range of a non-name prefix");
            return;
        }
        const VType* const rangeTypep = typeOfName(*rangep->a);
        if (!rangeTypep) {
            unsupportedError(stmt.flp, "generate over 'range of an unknown name");
            return;
        }
        const bool reverse = rangep->text == "reverse_range";
        left = reverse ? rangeTypep->right : rangeTypep->left;
        right = reverse ? rangeTypep->left : rangeTypep->right;
        up = reverse ? !rangeTypep->ascending : rangeTypep->ascending;
    } else if (!stmt.hi && stmt.lo && stmt.lo->kind == Expr::NAME) {
        unsupportedError(stmt.flp, "generate over a name that is not a subtype");
        return;
    } else if (stmt.lo && stmt.hi && !rangeConforms(*stmt.lo, *stmt.hi)) {
        return;
    } else if (!loopBounds(stmt.lo, stmt.hi, left, right) || originOf(left) >= 0) {
        unsupportedError(stmt.flp, "generate range that is not static");
        return;
    }
    if (up ? right < left : right > left) return;  // Empty range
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
        m_actualTypes.clear();
        hideOuterName(stmt.loopVar);
        m_consts[stmt.loopVar] = value;
        if (enumLoop) m_constTypes[stmt.loopVar] = paramType;
        emitLocalDecls(part, stmt, "__Vgen_", {stmt.loopVar});
        for (const auto& bodyConcp : stmt.body) {
            if (bodyConcp) emitConcurrent(*bodyConcp);
        }
        m_genSuffix = savedSuffix;
        if (value == right) break;
    }
}

//! One concurrent assignment, with the statements an inlined call's locals produced
//! The levels of a value that is only 'H' and 'L', else empty: one for all its elements, or
//! one for each from the left
static std::string weakLevels(const Expr& value) {
    if (value.kind == Expr::PAREN || value.kind == Expr::AGG_OTHERS) return weakLevels(*value.a);
    const std::string levels = value.kind == Expr::CHAR_LIT   ? std::string(1, value.charValue)
                               : value.kind == Expr::BITS_LIT ? value.spelling
                                                              : "";
    return levels.find_first_not_of("HL") == std::string::npos ? levels : "";
}

void Lowering::emitConcurrentAssign(const Concurrent& stmt) {
    // The assignment body is a statement list, so an inlined function's array local can
    // be a real variable here; a failure leaves statements behind, so they are dropped
    struct MaterializeScope final {
        Lowering* const selfp;  // Lowering whose flag is set
        const bool saved;  // Value of m_materializeLocals to restore
        explicit MaterializeScope(Lowering* lowerp)
            : selfp{lowerp}
            , saved{lowerp->m_materializeLocals} {
            selfp->m_materializeLocals = true;
        }
        ~MaterializeScope() {
            selfp->m_materializeLocals = saved;
            selfp->discardPendingStmts();
        }
    } const scope{this};
    if (stmt.kind == Concurrent::SEL_ASSIGN) {
        AstNodeStmt* const casep = lowerSelected(stmt);
        if (!casep) return;
        // A holding alternative makes the case a latch, as a conditional assignment is
        const VAlwaysKwd kwd
            = selectedHolds(stmt) ? VAlwaysKwd::ALWAYS_LATCH : VAlwaysKwd::CONT_ASSIGN;
        if (AstNodeStmt* const allp = takePendingFor(casep)) {
            m_modp->addStmtsp(new AstAlways{stmt.flp, kwd, nullptr, allp});
        }
        return;
    }
    if (stmt.target->kind == Expr::AGG_POSITIONAL || stmt.target->kind == Expr::AGG_NAMED) {
        if (stmt.kind != Concurrent::ASSIGN) {
            unsupportedError(stmt.flp, "aggregate target in a conditional or selected assignment");
            return;
        }
        AstNodeStmt* const bodyp
            = lowerAggregateAssign(stmt.flp, *stmt.target, *stmt.value, false, true);
        if (AstNodeStmt* const allp = takePendingFor(bodyp)) {
            m_modp->addStmtsp(new AstAlways{stmt.flp, VAlwaysKwd::CONT_ASSIGN, nullptr, allp});
        }
        return;
    }
    AstNodeExpr* const lhsp = lowerDesignator(*stmt.target, true);
    if (!lhsp) return;
    // A bare `x <= unaffected;` never assigns x. The target is lowered first, so its name
    // is still checked.
    if (stmt.kind == Concurrent::ASSIGN && stmt.waveform.empty()
        && stmt.value->kind == Expr::UNAFFECTED) {
        lhsp->deleteTree();
        return;
    }
    const VType ltype = typeOfTarget(*stmt.target, lhsp);
    // A whole null array is a no-op, and a zero-width assignment fails in V3Width
    if (ltype.isVector() && ltype.width == 0) {
        lhsp->deleteTree();
        return;
    }
    if (std::any_of(stmt.alternativeDelays.begin(), stmt.alternativeDelays.end(),
                    [&](const ExprP& delayp) { return delayp && !staticZeroDelay(delayp); })) {
        emitDelayedConditional(stmt, ltype, lhsp);
        return;
    }
    if (stmt.kind == Concurrent::COND_ASSIGN && concHasEdge(stmt)) {
        emitClockedConcurrentAssign(stmt, ltype, lhsp);
        return;
    }
    const bool holds = !stmt.alternatives.empty()
                       && (stmt.alternatives.back().second
                           || std::any_of(stmt.alternatives.begin(), stmt.alternatives.end(),
                                          [](const std::pair<ExprP, ExprP>& alt) {
                                              return alt.first->kind == Expr::UNAFFECTED;
                                          }));
    if (stmt.kind == Concurrent::COND_ASSIGN && holds) {
        // A missing else or an unaffected branch makes the target hold its value
        AstNodeStmt* const bodyp = lowerLatchedAlternatives(stmt, ltype, lhsp);
        lhsp->deleteTree();
        if (AstNodeStmt* const allp = takePendingFor(bodyp)) {
            m_modp->addStmtsp(new AstAlways{stmt.flp, VAlwaysKwd::ALWAYS_LATCH, nullptr, allp});
        }
        return;
    }
    AstNodeExpr* rhsp = nullptr;
    if (stmt.kind == Concurrent::COND_ASSIGN) {
        rhsp = lowerAlternatives(stmt, ltype);
    } else {
        rhsp = lowerValue(*stmt.value, ltype, "assignment value");
    }
    if (!rhsp) {
        lhsp->deleteTree();
        return;
    }
    if (!stmt.waveform.empty()) {
        emitConcurrentWaveform(stmt, ltype, lhsp, rhsp);
        return;
    }
    if (stmt.delay && !staticZeroDelay(stmt.delay)) {
        if (concurrentRunsOnce(stmt)) {
            emitDelayedOnce(stmt, ltype, lhsp, rhsp);
            return;
        }
        // A concurrent assignment delays each change of its value, which is the inertial
        // delay a Verilog continuous assignment has (IEEE 1076-2008 10.5.2.1)
        AstNodeStmt* const delayp = lowerDelay(*stmt.delay, stmt.flp);
        if (!delayp) {
            lhsp->deleteTree();
            rhsp->deleteTree();
            return;
        }
        m_modp->addStmtsp(
            new AstAlways{stmt.flp, VAlwaysKwd::CONT_ASSIGN, nullptr,
                          takePendingFor(new AstAssignW{stmt.flp, lhsp, rhsp, delayp})});
        return;
    }
    AstAssignW* const assignp = new AstAssignW{stmt.flp, lhsp, rhsp};
    const std::string levels
        = stmt.kind == Concurrent::ASSIGN ? weakLevels(*stmt.value) : std::string{};
    if (!levels.empty()
        || std::any_of(
            stmt.alternatives.begin(), stmt.alternatives.end(),
            [](const std::pair<ExprP, ExprP>& alt) { return !weakLevels(*alt.first).empty(); })) {
        m_designp->weakDrivers.emplace(assignp, levels);
    }
    m_modp->addStmtsp(
        new AstAlways{stmt.flp, VAlwaysKwd::CONT_ASSIGN, nullptr, takePendingFor(assignp)});
}

void Lowering::emitClockedConcurrentAssign(const Concurrent& stmt, const VType& ltype,
                                           AstNodeExpr* lhsp) {
    // Register clocked by the edge the condition names
    m_edges.clear();
    m_initial = false;
    // Names tested before the clocked branch, e.g. an asynchronous reset
    std::set<std::string> levelNames;
    for (const auto& alt : stmt.alternatives) {
        if (alt.second && containsEdgeCall(*alt.second)) break;
        if (alt.second) collectExprNames(*alt.second, levelNames);
    }
    AstNodeStmt* const bodyp = lowerClockedAlternatives(stmt, ltype, lhsp);
    const std::vector<Edge> edges = m_edges;
    m_edges.clear();
    AstSenItem* itemsp = nullptr;
    for (const Edge& edge : edges) {
        AstSenItem* const itemp = new AstSenItem{
            stmt.flp, edge.type, new AstVarRef{stmt.flp, edge.varp, VAccess::READ}};
        itemsp = itemsp ? AstNode::addNext<AstSenItem, AstSenItem>(itemsp, itemp) : itemp;
    }
    for (const std::string& name : levelNames) {
        const auto it = m_scope.find(name);
        if (it == m_scope.end()) continue;
        if (std::any_of(edges.begin(), edges.end(),
                        [&](const Edge& edge) { return edge.varp == it->second.varp; })) {
            continue;
        }
        AstSenItem* const itemp
            = new AstSenItem{stmt.flp, VEdgeType::ET_CHANGED,
                             new AstVarRef{stmt.flp, it->second.varp, VAccess::READ}};
        itemsp = itemsp ? AstNode::addNext<AstSenItem, AstSenItem>(itemsp, itemp) : itemp;
    }
    if (!bodyp || !itemsp) {
        if (bodyp) bodyp->deleteTree();
        if (itemsp) itemsp->deleteTree();
        lhsp->deleteTree();
        return;
    }
    m_modp->addStmtsp(new AstAlways{stmt.flp, VAlwaysKwd::ALWAYS, new AstSenTree{stmt.flp, itemsp},
                                    takePendingFor(bodyp)});
    lhsp->deleteTree();
}

//! A conditional assignment with `after` delays: a process keeps the pending transaction
//! of the inertial delay model (IEEE 1076-2008 10.5.2.2)
void Lowering::emitDelayedConditional(const Concurrent& stmt, const VType& ltype,
                                      AstNodeExpr* lhsp) {
    FileLine* const flp = stmt.flp;
    const std::string prefix = "__Vafter_" + std::to_string(++m_loopSeq) + "__";
    const VType time = timeType(flp);
    AstNodeDType* const bitp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    AstNodeDType* const countp = findBasic(flp, VBasicDTypeKwd::UINT32);
    AstNodeDType* const valueDtp
        = ltype.dtp ? ltype.dtp : findVectorWidth(flp, ltype.kwd, ltype.signing, ltype.width);
    const auto newVar = [&](const char* name, AstNodeDType* dtp) {
        AstVar* const varp = new AstVar{flp, VVarType::VAR, prefix + name, dtp};
        m_modp->addStmtsp(varp);
        return varp;
    };
    AstVar* const nextp = newVar("next", valueDtp);
    AstVar* const valuep = newVar("value", valueDtp);
    AstVar* const duep = newVar("due", time.dtp);
    AstVar* const pendingp = newVar("pending", bitp);
    AstVar* const seqp = newVar("seq", countp);
    AstVar* const wakep = newVar("wake", countp);
    const auto read = [&](AstVar* varp) { return new AstVarRef{flp, varp, VAccess::READ}; };
    const auto write = [&](AstVar* varp) { return new AstVarRef{flp, varp, VAccess::WRITE}; };
    const auto bit = [&](AstNodeExpr* exprp) {
        exprp->dtypep(bitp);
        return exprp;
    };
    const auto add = [](AstNodeStmt*& listp, AstNodeStmt* nodep) {
        listp = listp ? AstNode::addNext<AstNodeStmt, AstNodeStmt>(listp, nodep) : nodep;
    };

    m_edges.clear();
    const std::vector<bool> dead = maybeDead(conditionsOf(stmt.alternatives));
    AstNodeStmt* armsp = nullptr;
    bool ok = true;
    for (size_t i = stmt.alternatives.size(); ok && i-- > 0;) {
        const auto& alt = stmt.alternatives[i];
        const ExprP& delayp = stmt.alternativeDelays[i];
        AstNodeStmt* thenp = nullptr;
        if (alt.first->kind == Expr::UNAFFECTED) {
            thenp = new AstComment{flp, "unaffected"};
        } else {
            AstNodeExpr* const exprp = lowerValue(*alt.first, ltype, "assignment value", dead[i]);
            if (!exprp) {
                ok = false;
                break;
            }
            add(thenp, newVariableAssign(flp, write(nextp), exprp));
            AstNodeStmt* waitp = nullptr;  // Null for no delay
            AstNodeExpr* atp = makeNow(flp);
            if (delayp && !staticZeroDelay(delayp)) {
                waitp = lowerDelay(*delayp, flp);
                AstNodeExpr* const delayFsp = lowerExpr(*delayp, &time);
                if (!waitp || !delayFsp) {
                    if (waitp) waitp->deleteTree();
                    if (delayFsp) delayFsp->deleteTree();
                    atp->deleteTree();
                    thenp->deleteTree();
                    ok = false;
                    break;
                }
                atp = new AstAdd{flp, atp, resizeExpr(delayFsp, time, flp)};
                atp->dtypep(time.dtp);
            }
            // A pending transaction with the same value, due no later, stays
            AstNodeExpr* const samep
                = ltype.kind == VType::REAL
                      ? static_cast<AstNodeExpr*>(new AstEqD{flp, read(valuep), read(nextp)})
                      : new AstEqCase{flp, read(valuep), read(nextp)};
            AstNodeExpr* const soonerp = bit(new AstLte{flp, read(duep), atp->cloneTree(false)});
            AstNodeExpr* const keepp
                = bit(new AstAnd{flp, read(pendingp), bit(new AstAnd{flp, bit(samep), soonerp})});
            AstNodeStmt* schedulep = newVariableAssign(flp, write(valuep), read(nextp));
            add(schedulep, new AstAssign{flp, write(duep), atp});
            add(schedulep, new AstAssign{flp, write(pendingp), bitConst(flp, '1')});
            AstNodeExpr* const incp = new AstAdd{flp, read(seqp), makeIntConst(flp, 1)};
            incp->dtypep(countp);
            add(schedulep, new AstAssign{flp, write(seqp), incp});
            if (waitp) {
                // The same fork a delayed continuous assignment becomes: it drives when
                // the delay expires, unless a newer transaction replaced this one
                AstNodeStmt* drivep = new AstAssign{flp, write(wakep), read(seqp), waitp};
                AstNodeStmt* maturep = new AstAssign{flp, lhsp->cloneTree(false), read(valuep)};
                add(maturep, new AstAssign{flp, write(pendingp), bitConst(flp, '0')});
                AstNodeExpr* const latestp = bit(new AstEq{flp, read(wakep), read(seqp)});
                add(drivep,
                    new AstIf{flp, bit(new AstAnd{flp, read(pendingp), latestp}), maturep});
                AstFork* const forkp = new AstFork{flp, VJoinType::JOIN_NONE};
                forkp->addForksp(new AstForkItem{flp, drivep});
                add(schedulep, forkp);
            } else {
                // Without a delay it is a plain nonblocking assignment, one delta later
                add(schedulep, new AstAssignDly{flp, lhsp->cloneTree(false), read(valuep)});
                add(schedulep, new AstAssign{flp, write(pendingp), bitConst(flp, '0')});
            }
            add(thenp, new AstIf{flp, bit(new AstNot{flp, keepp}), schedulep});
        }
        if (!alt.second) {
            if (armsp) armsp->deleteTree();
            armsp = thenp;
            continue;
        }
        AstNodeExpr* const condp = lowerCond(*alt.second);
        if (!condp) {
            thenp->deleteTree();
            ok = false;
            break;
        }
        armsp = new AstIf{flp, condp, thenp, armsp};
    }
    // The drive below reads a run-time index too late, and a clock edge is not a level
    const bool refused = !m_edges.empty() || lhsp->exists([](const AstVarRef* refp) {
        return refp->access().isReadOnly();
    });
    m_edges.clear();
    if (ok && refused) {
        unsupportedError(flp,
                         "delay in a clocked or run-time indexed conditional signal assignment");
    }
    if (!ok || refused) {
        if (armsp) armsp->deleteTree();
        lhsp->deleteTree();
        return;
    }
    armsp = takePendingFor(armsp);

    // Evaluate at the start and on each event of what the statement reads, not of the
    // temporaries it writes itself
    std::set<const AstVar*> seen;
    armsp->foreachAndNext([&](const AstAssign* assignp) {
        assignp->lhsp()->foreach([&](const AstVarRef* refp) {
            if (refp->access().isWriteOrRW()) seen.insert(refp->varp());
        });
    });
    // The fork writes the target, which the statement may also read
    lhsp->foreach([&](const AstVarRef* refp) { seen.erase(refp->varp()); });
    AstSenItem* itemsp = nullptr;
    armsp->foreachAndNext([&](const AstVarRef* refp) {
        if (!refp->access().isReadOnly() || !seen.insert(refp->varp()).second) return;
        AstSenItem* const itemp = new AstSenItem{flp, VEdgeType::ET_CHANGED, read(refp->varp())};
        itemsp = itemsp ? AstNode::addNext<AstSenItem, AstSenItem>(itemsp, itemp) : itemp;
    });
    AstNodeStmt* initp = new AstAssign{flp, write(pendingp), bitConst(flp, '0')};
    add(initp, new AstAssign{flp, write(seqp), makeIntConst(flp, 0)});
    m_modp->addStmtsp(new AstInitialStatic{flp, initp});
    lhsp->deleteTree();
    if (itemsp) {
        add(armsp, new AstEventControl{flp, new AstSenTree{flp, itemsp}, nullptr});
        m_modp->addStmtsp(new AstAlways{flp, VAlwaysKwd::ALWAYS, nullptr, armsp});
    } else {
        m_modp->addStmtsp(new AstInitial{flp, armsp});
    }
}

//! Whether a delayed concurrent assignment runs once: it reads no signal that could start it
//! again, and its element times are static and do not decrease (IEEE 1076-2008 11.6)
bool Lowering::concurrentRunsOnce(const Concurrent& stmt) {
    std::set<std::string> names;
    collectExprNames(*stmt.value, names);
    for (const auto& element : stmt.waveform) collectExprNames(*element.first, names);
    for (const std::string& name : names) {
        if (m_scope.find(name) != m_scope.end()) return false;
    }
    int64_t previous = 0;
    const auto timeOk = [&](const ExprP& delayp) {
        int64_t fs = 0;
        if (delayp && !staticIntFold(delayp, fs)) return false;
        if (fs < previous) return false;
        previous = fs;
        return true;
    };
    return timeOk(stmt.delay)
           && std::all_of(
               stmt.waveform.begin(), stmt.waveform.end(),
               [&](const std::pair<ExprP, ExprP>& element) { return timeOk(element.second); });
}

//! The target takes each element at its time after the start of simulation
void Lowering::emitDelayedOnce(const Concurrent& stmt, const VType& ltype, AstNodeExpr* lhsp,
                               AstNodeExpr* rhsp) {
    AstNodeStmt* bodyp = nullptr;
    int64_t now = 0;
    const auto add = [&](const ExprP& delayp, AstNodeExpr* valuep) {
        int64_t fs = 0;
        if (delayp && !valueConforms(timeType(stmt.flp), *delayp, "delay")) {
            valuep->deleteTree();
            return false;
        }
        if (delayp) staticIntFold(delayp, fs);
        if (fs > now) {
            Expr step{Expr::PHYS_LIT};  // Without a unit it counts femtoseconds
            step.flp = stmt.flp;
            step.realValue = static_cast<double>(fs - now);
            AstNodeStmt* const delaystmtp = lowerDelay(step, stmt.flp);
            if (!delaystmtp) {
                valuep->deleteTree();
                return false;
            }
            bodyp = bodyp ? AstNode::addNext<AstNodeStmt, AstNodeStmt>(bodyp, delaystmtp)
                          : delaystmtp;
            now = fs;
        }
        AstNodeStmt* const assignp = new AstAssign{stmt.flp, lhsp->cloneTree(false), valuep};
        bodyp = bodyp ? AstNode::addNext<AstNodeStmt, AstNodeStmt>(bodyp, assignp) : assignp;
        return true;
    };
    bool ok = add(stmt.delay, rhsp);
    for (const auto& element : stmt.waveform) {
        if (!ok) break;
        AstNodeExpr* const elementp = lowerValue(*element.first, ltype, "assignment value");
        ok = elementp && add(element.second, elementp);
    }
    lhsp->deleteTree();
    if (!ok) {
        if (bodyp) bodyp->deleteTree();
        return;
    }
    m_modp->addStmtsp(new AstInitial{stmt.flp, takePendingFor(bodyp)});
}

void Lowering::emitConcurrentWaveform(const Concurrent& stmt, const VType& ltype,
                                      AstNodeExpr* lhsp, AstNodeExpr* rhsp) {
    int64_t previous = 0;
    if (stmt.delay) evalInt(*stmt.delay, previous);
    for (const auto& element : stmt.waveform) {
        int64_t fs = 0;
        if (element.second && !evalInt(*element.second, fs)) break;
        if (fs <= previous) {
            element.first->flp->v3error("VHDL: waveform element is not later than the one before "
                                        "it (IEEE 1076-2008 10.5.2.2).");
            lhsp->deleteTree();
            rhsp->deleteTree();
            return;
        }
        previous = fs;
    }
    if (concurrentRunsOnce(stmt)) {
        emitDelayedOnce(stmt, ltype, lhsp, rhsp);
        return;
    }
    // A waveform list repeats: each element after the first waits its own delay, and
    // the last element's delay closes the period (IEEE 1076-2008 11.6)
    AstNodeStmt* bodyp = new AstAssign{stmt.flp, lhsp, rhsp};
    const Expr* lastDelayp = stmt.delay.get();
    for (const auto& element : stmt.waveform) {
        if (element.second) {
            AstNodeStmt* const delayp = lowerDelay(*element.second, stmt.flp);
            if (!delayp) {
                bodyp->deleteTree();
                return;
            }
            bodyp = AstNode::addNext<AstNodeStmt, AstNodeStmt>(bodyp, delayp);
            lastDelayp = element.second.get();
        }
        AstNodeExpr* const elementp = lowerValue(*element.first, ltype, "assignment value");
        if (!elementp) {
            bodyp->deleteTree();
            return;
        }
        bodyp = AstNode::addNext<AstNodeStmt, AstNodeStmt>(
            bodyp, new AstAssign{stmt.flp, lhsp->cloneTree(false), elementp});
    }
    if (lastDelayp) {
        AstNodeStmt* const delayp = lowerDelay(*lastDelayp, stmt.flp);
        if (!delayp) {
            bodyp->deleteTree();
            return;
        }
        bodyp = AstNode::addNext<AstNodeStmt, AstNodeStmt>(bodyp, delayp);
    }
    m_modp->addStmtsp(new AstAlways{stmt.flp, VAlwaysKwd::ALWAYS, nullptr, takePendingFor(bodyp)});
}

//######################################################################
// Entry point

//! Elaborate a generic-package instance into the table under the instance name.

}  // namespace vhdlnative
