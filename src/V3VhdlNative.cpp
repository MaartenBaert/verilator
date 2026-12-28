// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Self-contained VHDL frontend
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
// VHDL frontend: a hand-written lexer/parser and a lowerer that emit an AST with
// committed dtypes before V3Width runs.
//
// Structure: Lexer -> Parser (frontend syntax tree) -> Lowering (Verilator AST).
// The parse of every file completes before any lowering, because VHDL design
// units are order independent and an architecture may name an entity declared in
// a later file.
//
// Implemented subset and known divergences: docs/vhdl/limitations.rst.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlNative.h"

#include "V3Error.h"
#include "V3FileLine.h"
#include "V3Global.h"
#include "V3VhdlNativeAst.h"
#include "V3VhdlNativeBind.h"
#include "V3VhdlNativeLower.h"

#include <algorithm>
#include <cctype>
#include <deque>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace vhdlnative {

int Speculation::s_depth = 0;
int Speculation::s_failures = 0;
int Speculation::s_serial = 0;
int Speculation::s_innermost = 0;

void unsupportedError(FileLine* flp, const std::string& what) {
    flp->v3warn(E_UNSUPPORTED, "Unsupported: VHDL " + what + ".");
}

}  // namespace vhdlnative

//######################################################################
// V3VhdlNative

namespace {

//! The labels of a comma separated instantiation list
std::vector<std::string> splitLabels(const std::string& list) {
    std::vector<std::string> out;
    std::size_t begin = 0;
    while (true) {
        const std::size_t comma = list.find(',', begin);
        const std::size_t end = comma == std::string::npos ? list.size() : comma;
        if (end > begin) out.push_back(list.substr(begin, end - begin));
        if (comma == std::string::npos) break;
        begin = comma + 1;
    }
    return out;
}

//! The instance of the given label, searching a statement list and its nested bodies
const vhdlnative::Concurrent*
findInstance(const std::vector<std::unique_ptr<vhdlnative::Concurrent>>& stmts,
             const std::string& label) {
    for (const std::unique_ptr<vhdlnative::Concurrent>& statement : stmts) {
        if (!statement) continue;
        if (statement->kind == vhdlnative::Concurrent::INSTANCE
            && statement->instanceLabel == label) {
            return statement.get();
        }
        const vhdlnative::Concurrent* const foundp = findInstance(statement->body, label);
        if (foundp) return foundp;
    }
    return nullptr;
}

//! The entity names an architecture instantiates, searching nested statement bodies
void collectInstances(const std::vector<std::unique_ptr<vhdlnative::Concurrent>>& stmts,
                      std::set<std::string>& out) {
    for (const std::unique_ptr<vhdlnative::Concurrent>& statement : stmts) {
        if (!statement) continue;
        if (statement->kind == vhdlnative::Concurrent::INSTANCE)
            out.insert(statement->instanceName);
        collectInstances(statement->body, out);
        for (const vhdlnative::GenBranch& branch : statement->branches) {
            collectInstances(branch.stmts, out);
        }
    }
}

//! The (entity, architecture) pairs an architecture selects, searching nested bodies
void collectArchSelections(const std::vector<std::unique_ptr<vhdlnative::Concurrent>>& stmts,
                           std::set<std::pair<std::string, std::string>>& out) {
    for (const std::unique_ptr<vhdlnative::Concurrent>& statement : stmts) {
        if (!statement) continue;
        if (statement->kind == vhdlnative::Concurrent::INSTANCE
            && !statement->architectureName.empty()) {
            out.emplace(statement->instanceName, statement->architectureName);
        }
        collectArchSelections(statement->body, out);
        for (const vhdlnative::GenBranch& branch : statement->branches) {
            collectArchSelections(branch.stmts, out);
        }
    }
}

//! Visit the entities the named one instantiates, then the named one itself, so no entity is
//! elaborated before a child it instantiates. `visiting` breaks a cycle, which VHDL forbids
//! and the frontend then reports as an instance whose child has no port.
void orderVisit(const std::string& name,
                const std::map<std::string, const vhdlnative::EntityUnit*>& byName,
                const std::map<std::string, std::set<std::string>>& instantiatedBy,
                std::set<std::string>& done, std::set<std::string>& visiting,
                std::vector<const vhdlnative::EntityUnit*>& order) {
    if (!done.insert(name).second || !visiting.insert(name).second) return;
    const auto childIt = instantiatedBy.find(name);
    if (childIt != instantiatedBy.end()) {
        for (const std::string& child : childIt->second) {
            orderVisit(child, byName, instantiatedBy, done, visiting, order);
        }
    }
    visiting.erase(name);
    const auto entityIt = byName.find(name);
    if (entityIt != byName.end()) order.push_back(entityIt->second);
}

//! The packages that a predefined context of the IEEE library makes visible (IEEE 1076-2008
//! 16.8), or none for another name
std::vector<vhdlnative::UseClause> ieeeContextUses(const std::vector<std::string>& names) {
    std::vector<vhdlnative::UseClause> uses;
    if (names.front() != "ieee") return uses;
    const auto add = [&uses](const char* pkg) {
        vhdlnative::UseClause use;
        use.lib = "ieee";
        use.pkg = pkg;
        uses.push_back(std::move(use));
    };
    if (names.back() == "ieee_std_context") {
        add("std_logic_1164");
        add("numeric_std");
    } else if (names.back() == "ieee_bit_context") {
        add("numeric_bit");
    }
    return uses;
}

using ContextMap = std::map<std::string, const vhdlnative::ContextUnit*>;

//! Append the uses of the contexts that a clause references, following nested references
void appendContextUses(const vhdlnative::ContextClause& clause, const ContextMap& contexts,
                       std::set<const vhdlnative::ContextUnit*>& done,
                       std::vector<vhdlnative::UseClause>& uses) {
    for (const vhdlnative::ContextReference& reference : clause.contexts) {
        const std::vector<vhdlnative::UseClause> predefined = ieeeContextUses(reference.names);
        if (!predefined.empty()) {
            uses.insert(uses.end(), predefined.begin(), predefined.end());
            continue;
        }
        // An unknown context is left for the name check to report
        const auto it = contexts.find(reference.names.back());
        if (it == contexts.end() || !done.insert(it->second).second) continue;
        uses.insert(uses.end(), it->second->uses.begin(), it->second->uses.end());
        appendContextUses(*it->second, contexts, done, uses);
    }
}

//! Make the packages of every referenced context visible to the referencing design unit
void expandContexts(vhdlnative::DesignLibrary& library) {
    ContextMap byName;
    for (const vhdlnative::ContextUnit& context : library.contexts) {
        if (byName.emplace(context.name, &context).second) continue;
        context.flp->v3error("Duplicate VHDL context: '" + context.name + "'.");
    }
    const auto expand = [&](auto& units) {
        for (vhdlnative::ContextClause& unit : units) {
            std::set<const vhdlnative::ContextUnit*> done;
            std::vector<vhdlnative::UseClause> uses;
            appendContextUses(unit, byName, done, uses);
            unit.uses.insert(unit.uses.end(), uses.begin(), uses.end());
        }
    };
    expand(library.entities);
    expand(library.archs);
    expand(library.packages);
    expand(library.packageInstances);
    expand(library.configurations);
    // An instance in an architecture also sees what the entity does
    for (vhdlnative::PackageInstance& inst : library.packageInstances) {
        for (const vhdlnative::EntityUnit& entity : library.entities) {
            if (inst.entityName != entity.name) continue;
            inst.uses.insert(inst.uses.end(), entity.uses.begin(), entity.uses.end());
            break;
        }
    }
}

//! Entity name -> the last analyzed architecture implementing it
using ArchByEntity = std::map<std::string, const vhdlnative::Architecture*>;

//! State shared by the elaboration steps of one frontend run
struct EmitContext final {
    explicit EmitContext(AstNetlist* netlistp)
        : m_rootp{netlistp} {}
    AstNetlist* const m_rootp;  // Netlist the frontend emits into
    std::vector<AstNodeModule*> topps;  // Modules no other instantiates, or the one asked for
    vhdlnative::DesignLibrary library;  // Design units parsed from all files
    vhdlnative::Design design;  // Design context shared by the lowering steps
    vhdlnative::PackageTable packages;  // Elaborated packages
    vhdlnative::ModuleMap modules;  // Module of each entity, by folded name
    ArchByEntity archByEntity;  // Architecture bound to each entity
    const vhdlnative::ConfigurationUnit* topConfigp = nullptr;  // --top-module names it
    std::string topName;  // Folded entity of the requested top, empty when none is
    // Entities in elaboration order, instantiated entities first
    std::vector<const vhdlnative::EntityUnit*> order;
    std::set<std::string> entityNames;  // Entity names elaborated so far, to reject duplicates
    std::set<std::string> deletedModules;  // Entity names whose base module is removed
    //! Those modules. The tables of `design` have pointers to what is in them, so that has to
    //! stay until the last use of these tables, or a new node could take its address.
    std::vector<AstModule*> removedps;
    // Entities whose generics lack defaults, elaborated per instance
    std::vector<const vhdlnative::EntityUnit*> unelaborated;
    // Entities with unconstrained ports, elaborated per instance
    std::vector<const vhdlnative::EntityUnit*> portUnelaborated;
};

//! The instances of a statement list and its nested bodies, in source order
void collectInstanceStmts(const std::vector<std::unique_ptr<vhdlnative::Concurrent>>& stmts,
                          std::vector<vhdlnative::Concurrent*>& out) {
    for (const std::unique_ptr<vhdlnative::Concurrent>& statement : stmts) {
        if (!statement) continue;
        if (statement->kind == vhdlnative::Concurrent::INSTANCE) out.push_back(statement.get());
        collectInstanceStmts(statement->body, out);
        for (const vhdlnative::GenBranch& branch : statement->branches) {
            collectInstanceStmts(branch.stmts, out);
        }
    }
}

//! The value of each generic of the component that an instance names
using ComponentValues = std::map<const vhdlnative::Declaration*, const vhdlnative::Expr*>;
ComponentValues componentValues(const vhdlnative::Concurrent& instance) {
    ComponentValues out;
    if (!instance.componentp) return out;
    for (const vhdlnative::GenericDecl& generic : instance.componentp->generics) {
        for (const vhdlnative::DeclaredName& name : generic.names) {
            const vhdlnative::Expr*& valuep = out[name.declp];
            valuep = generic.init.get();
            for (const vhdlnative::PortAssoc& given : instance.genericAssociations) {
                if (given.formal == name.first && given.actual) valuep = given.actual.get();
            }
        }
    }
    return out;
}

//! Put the values of the generics of a component in the place of their names
void replaceGenerics(vhdlnative::ExprP& exprp, const ComponentValues& values) {
    if (!exprp) return;
    const auto it = values.find(exprp->declp);
    if (exprp->kind == vhdlnative::Expr::NAME && it != values.end() && it->second) {
        exprp = vhdlnative::cloneExpr(*it->second);
        return;
    }
    for (vhdlnative::ExprP* const partp : {&exprp->a, &exprp->b, &exprp->c}) {
        replaceGenerics(*partp, values);
    }
    for (vhdlnative::ExprP& argp : exprp->args) replaceGenerics(argp, values);
    for (std::vector<vhdlnative::ExprP>& choices : exprp->choices) {
        for (vhdlnative::ExprP& choicep : choices) replaceGenerics(choicep, values);
    }
}

//! The generic map of a binding indication gives the entity's generics a value of their own,
//! over the one the instance's generic map gave
void applyBindingGenericMap(const vhdlnative::ConfigurationUnit& config,
                            const vhdlnative::ConfigBinding& binding,
                            vhdlnative::Concurrent& instance) {
    instance.subprogramActuals.insert(instance.subprogramActuals.end(),
                                      binding.subprogramActuals.begin(),
                                      binding.subprogramActuals.end());
    const ComponentValues values = componentValues(instance);
    std::vector<vhdlnative::PortAssoc> assocs;
    for (const vhdlnative::PortAssoc& bound : binding.genericMap) {
        vhdlnative::PortAssoc assoc;
        assoc.flp = bound.flp;
        assoc.formal = bound.formal;
        assoc.formalSpelling = bound.formalSpelling;
        if (bound.actual) {
            assoc.actual = vhdlnative::cloneExpr(*bound.actual);
            replaceGenerics(assoc.actual, values);
        }
        assocs.push_back(std::move(assoc));
    }
    for (vhdlnative::PortAssoc& assoc : assocs) {
        const auto sameFormal
            = [&](const vhdlnative::PortAssoc& other) { return other.formal == assoc.formal; };
        const auto it = std::find_if(instance.genericAssociations.begin(),
                                     instance.genericAssociations.end(), sameFormal);
        if (it != instance.genericAssociations.end()) {
            *it = std::move(assoc);
        } else {
            instance.genericAssociations.push_back(std::move(assoc));
        }
    }
}

//! Apply one binding of a configuration to the instances of the architecture it configures
void applyConfigBinding(const vhdlnative::ConfigurationUnit& config,
                        const vhdlnative::ConfigBinding& binding,
                        const std::vector<vhdlnative::Concurrent*>& instances,
                        const std::set<std::string>& namedLabels,
                        std::set<const vhdlnative::Concurrent*>& configured) {
    const std::vector<std::string> labels = splitLabels(binding.instances);
    std::set<std::string> found;
    for (vhdlnative::Concurrent* const instp : instances) {
        const bool listed
            = std::find(labels.begin(), labels.end(), instp->instanceLabel) != labels.end();
        const bool matches
            = binding.all || binding.others ? instp->instanceName == binding.component : listed;
        // `others` leaves the instances that a binding of the configuration names
        if (!matches || (binding.others && namedLabels.count(instp->instanceLabel))) continue;
        found.insert(instp->instanceLabel);
        if (!instp->entityInstantiation && instp->instanceName != binding.entity) {
            // The component is bound to an entity of another name; its ports and generics
            // pair with the entity's by name, as for a default binding
            instp->instanceName = binding.entity;
            applyBindingGenericMap(config, binding, *instp);
            if (!binding.architecture.empty()) instp->architectureName = binding.architecture;
            configured.insert(instp);
        } else if (instp->entityInstantiation && instp->instanceName != binding.entity) {
            binding.flp->v3error("VHDL configuration '" + config.spelling + "' rebinds instance '"
                                 + instp->instanceLabel + "' to entity '" + binding.entity
                                 + "', not to the '" + instp->instanceName + "' it instantiates.");
        } else if (binding.architecture.empty()) {
            applyBindingGenericMap(config, binding, *instp);
            continue;
        } else if (configured.count(instp) && instp->architectureName != binding.architecture) {
            vhdlnative::unsupportedError(binding.flp,
                                         "configurations selecting different architectures for "
                                         "instance '"
                                             + instp->instanceLabel + "'");
        } else {
            // A configuration declaration overrides a specification or an instance's own choice
            instp->architectureName = binding.architecture;
            applyBindingGenericMap(config, binding, *instp);
            configured.insert(instp);
        }
    }
    for (const std::string& label : labels) {
        if (!found.count(label)) {
            binding.flp->v3error("VHDL configuration '" + config.spelling + "' binds instance '"
                                 + label + "', which the architecture does not instantiate.");
        }
    }
}

//! The configuration that --top-module names, or null
const vhdlnative::ConfigurationUnit*
findTopConfiguration(const vhdlnative::DesignLibrary& library) {
    const std::string name = VString::downcase(v3Global.opt.topModule());
    for (const vhdlnative::EntityUnit& entity : library.entities) {
        if (entity.name == name) return nullptr;
    }
    for (const vhdlnative::ConfigurationUnit& config : library.configurations) {
        if (config.name == name) return &config;
    }
    return nullptr;
}

//! `use configuration work.X` binds the entity and the architecture that X configures
void resolveUsedConfigurations(vhdlnative::DesignLibrary& library) {
    for (vhdlnative::ConfigurationUnit& config : library.configurations) {
        for (vhdlnative::ConfigBinding& binding : config.bindings) {
            for (const vhdlnative::ConfigurationUnit& used : library.configurations) {
                if (used.name != binding.configuration) continue;
                binding.entity = used.entityName;
                binding.architecture = used.archName;
            }
        }
    }
}

//! Bind each entity to one architecture and apply the configuration bindings. Another
//! configuration of the entity that the top configuration configures does not apply.
ArchByEntity resolveArchitectures(vhdlnative::DesignLibrary& library,
                                  const vhdlnative::ConfigurationUnit* topConfigp) {
    // The last analyzed architecture is the default
    ArchByEntity archByEntity;
    for (const vhdlnative::Architecture& arch : library.archs) {
        archByEntity[arch.entityName] = &arch;
    }
    // `label : configuration work.X` instantiates the entity of X with the architecture X
    // selects; X's own bindings apply to that entity like any configuration's
    for (vhdlnative::Architecture& arch : library.archs) {
        std::vector<vhdlnative::Concurrent*> instances;
        collectInstanceStmts(arch.stmts, instances);
        for (vhdlnative::Concurrent* const instp : instances) {
            if (!instp->configurationInstantiation) continue;
            instp->configurationInstantiation = false;
            const auto configIt
                = std::find_if(library.configurations.begin(), library.configurations.end(),
                               [&](const vhdlnative::ConfigurationUnit& config) {
                                   return config.name == instp->instanceName;
                               });
            if (configIt == library.configurations.end()) {
                instp->flp->v3error("VHDL: instance '" + instp->instanceLabel
                                    + "' names configuration '" + instp->instanceName
                                    + "', which was not analyzed.");
                instp->instanceName.clear();  // Already reported; elaboration skips the instance
                continue;
            }
            instp->instanceName = configIt->entityName;
            instp->architectureName = configIt->archName;
        }
    }
    resolveUsedConfigurations(library);
    std::set<const vhdlnative::Concurrent*> configured;  // Instances a configuration selected
    // A configuration selects the architecture of the instances it binds. A binding that
    // names no architecture leaves the instance as written.
    for (const vhdlnative::ConfigurationUnit& config : library.configurations) {
        for (const std::string& used : config.usedConfigurations) {
            const bool known = std::any_of(
                library.configurations.begin(), library.configurations.end(),
                [&](const vhdlnative::ConfigurationUnit& other) { return other.name == used; });
            if (!known) {
                config.flp->v3error("VHDL configuration '" + config.spelling
                                    + "' uses configuration '" + used
                                    + "', which was not analyzed.");
            }
        }
        if (topConfigp && &config != topConfigp && config.entityName == topConfigp->entityName) {
            continue;
        }
        const auto archIt = archByEntity.find(config.entityName);
        if (archIt == archByEntity.end()) {
            config.flp->v3error("VHDL configuration '" + config.spelling + "' configures entity '"
                                + config.entityName + "', which has no architecture.");
            continue;
        }
        // The configuration configures the architecture it names, which need not be the
        // one an instance gets when it names none
        vhdlnative::Architecture* configuredp = nullptr;
        for (vhdlnative::Architecture& arch : library.archs) {
            if (arch.entityName == config.entityName && arch.name == config.archName) {
                configuredp = &arch;
            }
        }
        if (!configuredp) {
            config.flp->v3error("VHDL configuration '" + config.spelling + "' names architecture '"
                                + config.archName + "', which entity '" + config.entityName
                                + "' does not have.");
            continue;
        }
        if (&config == topConfigp) archByEntity[config.entityName] = configuredp;
        std::vector<vhdlnative::Concurrent*> instances;
        collectInstanceStmts(configuredp->stmts, instances);
        std::set<std::string> namedLabels;
        for (const vhdlnative::ConfigBinding& binding : config.bindings) {
            for (const std::string& label : splitLabels(binding.instances)) {
                namedLabels.insert(label);
            }
        }
        for (const bool others : {false, true}) {
            for (const vhdlnative::ConfigBinding& binding : config.bindings) {
                // An unknown configuration after `use configuration` is reported above
                if (binding.others == others && !binding.entity.empty()) {
                    applyConfigBinding(config, binding, instances, namedLabels, configured);
                }
            }
        }
    }
    return archByEntity;
}

//! Lower the declarative parts and create the module of every entity first, so instances
//! can bind to any of them
void prepareModules(EmitContext& ctx) {
    ctx.design.declarations = ctx.library.declarations;
    ctx.design.standard.reset(new vhdlnative::StandardTypes{*ctx.design.declarations});
    ctx.design.externalConstants = ctx.library.externalConstants;
    ctx.design.readAttributes = ctx.library.readAttributes;
    ctx.design.timedUpdates = ctx.library.timedUpdates;
    vhdlnative::lowerPackages(ctx.library, ctx.m_rootp, ctx.packages, ctx.design);
    vhdlnative::createModules(ctx.library.entities, ctx.m_rootp, ctx.modules);
    for (const vhdlnative::EntityUnit& entity : ctx.library.entities) {
        ctx.design.entities[entity.name] = &entity;
    }
    for (const auto& entry : ctx.archByEntity) ctx.design.archs[entry.first] = entry.second;
    for (const vhdlnative::Architecture& arch : ctx.library.archs) {
        ctx.design.archsByName[arch.entityName][arch.name] = &arch;
    }
    vhdlnative::collectUnconstrainedPorts(ctx.library, ctx.m_rootp, ctx.packages, ctx.design);
}

//! Create a module for each architecture explicitly selected by an instance
void createSelectedArchModules(EmitContext& ctx) {
    // An instance that names an architecture gets a module lowered with it. An entity whose
    // base module needs instance bindings is specialized instead, and that path picks the
    // architecture per instance.
    std::set<std::pair<std::string, std::string>> archSelections;
    for (const vhdlnative::Architecture& arch : ctx.library.archs) {
        collectArchSelections(arch.stmts, archSelections);
    }
    for (const auto& selection : archSelections) {
        const auto entityIt = ctx.design.entities.find(selection.first);
        if (entityIt == ctx.design.entities.end()) continue;  // Reported at the instance
        const auto archIt = ctx.design.archsByName[selection.first].find(selection.second);
        if (archIt == ctx.design.archsByName[selection.first].end()) continue;  // Reported
        if (vhdlnative::entityNeedsSpecialization(*entityIt->second, ctx.design)) continue;
        const auto defaultIt = ctx.design.archs.find(selection.first);
        if (defaultIt != ctx.design.archs.end() && defaultIt->second->name == selection.second) {
            continue;  // The base module already uses this architecture
        }
        const std::string moduleName
            = selection.first + "__Varch" + std::to_string(++ctx.design.specSeq);
        AstModule* const modp
            = new AstModule{archIt->second->flp, moduleName, archIt->second->libname};
        modp->inLibrary(archIt->second->inLibrary);
        ctx.m_rootp->addModulesp(modp);
        ctx.modules[moduleName] = modp;
        ctx.design.archModules[selection] = modp;
    }
}

//! Order entities so an entity follows the ones its architectures instantiate
void orderEntities(EmitContext& ctx) {
    std::map<std::string, const vhdlnative::EntityUnit*> entityByName;
    std::map<std::string, std::set<std::string>> instantiatedBy;
    for (const vhdlnative::EntityUnit& entity : ctx.library.entities) {
        entityByName.emplace(entity.name, &entity);
    }
    // Every architecture of an entity contributes dependencies: an instance may select one
    // that the default architecture does not use
    for (const vhdlnative::Architecture& arch : ctx.library.archs) {
        if (entityByName.count(arch.entityName)) {
            collectInstances(arch.stmts, instantiatedBy[arch.entityName]);
        }
    }
    // An instance of an entity that reaches back to its parent is a recursion, which does not
    // make the child a non-top: its only users are its own cycle
    for (const auto& edge : instantiatedBy) {
        ctx.design.subEntities.insert(edge.second.begin(), edge.second.end());
        for (const std::string& child : edge.second) {
            std::set<std::string> seen;
            std::vector<std::string> work{child};
            while (!work.empty()) {
                const std::string name = work.back();
                work.pop_back();
                if (name == edge.first) {
                    ctx.design.recursiveEdges.emplace(edge.first, child);
                    break;
                }
                if (!seen.insert(name).second) continue;
                const auto next = instantiatedBy.find(name);
                if (next != instantiatedBy.end()) {
                    work.insert(work.end(), next->second.begin(), next->second.end());
                }
            }
        }
    }
    {
        std::set<std::string> done;
        std::set<std::string> visiting;
        for (const vhdlnative::EntityUnit& entity : ctx.library.entities) {
            if (entityByName[entity.name] != &entity) {
                ctx.order.push_back(&entity);  // A second entity of this name; reported below
                continue;
            }
            if (!done.count(entity.name)) {
                orderVisit(entity.name, entityByName, instantiatedBy, done, visiting, ctx.order);
            }
        }
    }
}

//! Elaborate every entity in dependency order, recording the ones needing an instance
void elaborateEntities(EmitContext& ctx) {
    for (const vhdlnative::EntityUnit* const entryp : ctx.order) {
        const vhdlnative::EntityUnit& entity = *entryp;
        if (!ctx.entityNames.insert(entity.name).second) {
            entity.flp->v3error("Duplicate VHDL entity: '" + entity.spelling + "'.");
            continue;
        }
        const auto it = ctx.archByEntity.find(entity.name);
        if (it == ctx.archByEntity.end()) {
            entity.flp->v3error("Entity '" + entity.spelling
                                + "' has no architecture; cannot elaborate it.");
            continue;
        }
        if (ctx.design.unconstrainedPorts.count(&entity)) {
            // Only an instance's actuals fix the port ranges
            ctx.portUnelaborated.push_back(&entity);
            continue;
        }
        if (!vhdlnative::lower(ctx.m_rootp, entity, *it->second, ctx.modules[entity.name],
                               ctx.packages, ctx.modules, ctx.design)) {
            ctx.unelaborated.push_back(&entity);
            continue;
        }
        // Lower every additional architecture an instance selects, with the same generic
        // defaults the base module used
        for (const auto& entry : ctx.design.archModules) {
            if (entry.first.first != entity.name) continue;
            const auto byName = ctx.design.archsByName.find(entity.name);
            if (byName == ctx.design.archsByName.end()) continue;
            const auto archIt = byName->second.find(entry.first.second);
            if (archIt == byName->second.end()) continue;
            vhdlnative::lower(ctx.m_rootp, entity, *archIt->second, entry.second, ctx.packages,
                              ctx.modules, ctx.design);
        }
    }
}

//! A top entity takes no generic map, so a generic without a default cannot be bound
void reportUnboundTop(const vhdlnative::EntityUnit& entity) {
    std::string generic;
    for (const vhdlnative::GenericDecl& gen : entity.generics) {
        if (!gen.init && !gen.names.empty()) {
            generic = gen.names.front().second;
            break;
        }
    }
    entity.flp->v3error(
        "VHDL: top entity '" + entity.spelling + "' "
        + (generic.empty() ? "has a generic whose default does not elaborate"
                           : "has generic '" + generic + "' without a default value")
        + ". --top-module does not set VHDL generics; give it a default, or instantiate it "
          "under a wrapper entity.");
}

//! Report the values of a wrong length, and what may simulate unlike the synthesized logic, in
//! the modules that are part of the design
void reportLiveNotes(EmitContext& ctx, const std::string& topName) {
    std::map<std::string, AstNodeModule*> byName;
    for (AstNodeModule* modp = ctx.m_rootp->modulesp(); modp;
         modp = VN_AS(modp->nextp(), NodeModule)) {
        byName[modp->name()] = modp;
    }
    std::vector<AstNodeModule*> pending;
    if (v3Global.opt.topModule().empty()) {
        for (const auto& entry : ctx.modules) {
            if (entry.second && !ctx.deletedModules.count(entry.first)
                && !ctx.design.instantiated.count(entry.first)) {
                pending.push_back(entry.second);
            }
        }
    } else {
        // The top may be a SystemVerilog module
        const auto entityIt = ctx.modules.find(topName);
        const auto svIt = byName.find(v3Global.opt.topModule());
        if (entityIt != ctx.modules.end() && entityIt->second) {
            pending.push_back(entityIt->second);
        } else if (svIt != byName.end()) {
            pending.push_back(svIt->second);
        }
    }
    ctx.topps = pending;
    std::set<const AstNode*> live{nullptr};  // A package has no module
    while (!pending.empty()) {
        AstNodeModule* const modp = pending.back();
        pending.pop_back();
        if (!live.insert(modp).second) continue;
        modp->foreach([&](const AstCell* cellp) {
            const auto it = byName.find(cellp->modName());
            if (it != byName.end()) pending.push_back(it->second);
        });
    }
    for (const vhdlnative::Design::LengthError& error : ctx.design.lengthErrors) {
        if (live.count(error.modp)) error.flp->v3error(error.message);
    }
    for (const vhdlnative::Design::AuditNote& note : ctx.design.auditNotes) {
        if (!live.count(note.modp)) continue;
        if (note.sensitivity) {
            note.flp->v3warn(VHDLSENS, note.message);
        } else {
            note.flp->v3warn(VHDLAUDIT, note.message);
        }
    }
}

//! Report unelaborated entities and remove the base modules no instance binds to
void finishElaboration(EmitContext& ctx) {
    for (const vhdlnative::Architecture& arch : ctx.library.archs) {
        if (!ctx.entityNames.count(arch.entityName)) {
            arch.flp->v3error("VHDL architecture does not name a declared entity.");
        }
    }
    // An entity whose generics have no defaults elaborates only through instances, so it
    // cannot be the requested top
    const std::string& topName = ctx.topName;
    for (const vhdlnative::EntityUnit* const entityp : ctx.unelaborated) {
        if (entityp->name == topName) {
            reportUnboundTop(*entityp);
            continue;
        }
        const bool covered = vhdlnative::specializationCovers(ctx.design, entityp->name, false);
        if (covered) {
            // Only the specializations are referenced; the empty base would look like a top
            ctx.deletedModules.insert(entityp->name);
        } else if (ctx.design.instantiated.count(entityp->name)) {
            entityp->flp->v3error("VHDL: entity '" + entityp->spelling
                                  + "' has a generic without a default value, and no instance "
                                    "binds it.");
        } else if (ctx.modules[entityp->name]) {
            // An entity no instance names is not part of the design: nothing binds its
            // generics, and an empty module would look like another top
            ctx.deletedModules.insert(entityp->name);
        }
    }
    // An entity with unconstrained ports elaborates only through its instances
    for (const vhdlnative::EntityUnit* const entityp : ctx.portUnelaborated) {
        const bool covered = vhdlnative::specializationCovers(ctx.design, entityp->name, true);
        if (covered) {
            ctx.deletedModules.insert(entityp->name);
        } else {
            // At the port, matching the message a top-level use of the type would give
            const vhdlnative::PortDecl& port = *ctx.design.unconstrainedPorts.at(entityp);
            vhdlnative::unsupportedError(port.flp, "unconstrained type '" + port.type.mark + "'");
        }
    }
    // A base module no instance binds to is dead: it has no parent and would look like
    // another top. An instance that binds nothing uses the base itself.
    for (const auto& entry : ctx.modules) {
        if (!ctx.design.instantiated.count(entry.first)) continue;
        if (ctx.design.baseUsed.count(entry.first) || entry.first == topName) continue;
        ctx.deletedModules.insert(entry.first);
    }
    reportLiveNotes(ctx, topName);
    for (const std::string& name : ctx.deletedModules) {
        if (AstModule* const modp = ctx.modules[name]) {
            ctx.modules[name] = nullptr;
            modp->unlinkFrBack();
            ctx.removedps.push_back(modp);
        }
    }
}

//######################################################################
//! The names each package of libraries STD and IEEE declares, over all editions of the standard;
//! of STANDARD also the implicit file and conversion subprograms. No names: not listed here.
const std::map<std::string, std::string>& predefinedNames() {
    static const std::map<std::string, std::string> names = {
        {"env", "call_path_element call_path_vector call_path_vector_ptr clearpslstate "
                "clearvhdlassert dayofweek dir_close dir_create_status dir_createdir "
                "dir_delete_status dir_deletedir dir_deletefile dir_itemexists dir_itemisdir "
                "dir_itemisfile dir_open dir_open_status dir_separator dir_workingdir directory "
                "directory_items epoch file_delete_status file_line file_name file_path finish "
                "friday get_call_path getenv getpslcoverassert getvhdlassertcount "
                "getvhdlassertenable getvhdlassertformat getvhdlreadseverity gmtime "
                "isvhdlassertfailed localtime monday pslassertfailed pslisassertcovered "
                "psliscovered resolution_limit saturday seconds_to_time setpslcoverassert "
                "setvhdlassertenable setvhdlassertformat setvhdlreadseverity "
                "status_access_denied status_error status_item_exists status_no_directory "
                "status_no_file status_not_empty status_not_found status_ok stop sunday "
                "thursday time_record time_to_seconds to_string tool_edition tool_name "
                "tool_type tool_vendor tool_version tuesday vhdl_version wednesday"},
        {"fixed_float_types",
         "fixed_overflow_style_type fixed_round fixed_round_style_type fixed_saturate "
         "fixed_truncate fixed_wrap round_inf round_nearest round_neginf round_type "
         "round_zero"},
        {"fixed_generic_pkg",
         "add_carry binary_read binary_write boolean bread bwrite divide find_leftmost "
         "find_rightmost fixed_guard_bits fixed_overflow_style fixed_overflow_style_type "
         "fixed_round_style fixed_round_style_type from_binary_string from_bstring "
         "from_hex_string from_hstring from_octal_string from_ostring from_string "
         "hex_read hex_write hread hwrite is_negative is_x maximum minimum modulo "
         "natural no_warning octal_read octal_write oread owrite read reciprocal "
         "remainder resize saturate scalb sfix_high sfix_low sfixed sfixed_high "
         "sfixed_low shift_left shift_right std_match to_01 to_binary_string to_bstring "
         "to_hex_string to_hstring to_integer to_octal_string to_ostring to_real to_sfix "
         "to_sfixed to_signed to_slv to_std_logic_vector to_std_ulogic_vector "
         "to_stdlogicvector to_stdulogicvector to_string to_sulv to_ufix to_ufixed "
         "to_unsigned to_ux01 to_x01 to_x01z u_sfixed u_ufixed ufix_high ufix_low ufixed "
         "ufixed_high ufixed_low unresolved_sfixed unresolved_ufixed write"},
        {"fixed_pkg",
         "add_carry binary_read binary_write boolean bread bwrite divide find_leftmost "
         "find_rightmost fixed_guard_bits fixed_overflow_style fixed_overflow_style_type "
         "fixed_round_style fixed_round_style_type from_binary_string from_bstring "
         "from_hex_string from_hstring from_octal_string from_ostring from_string "
         "hex_read hex_write hread hwrite is_negative is_x maximum minimum modulo "
         "natural no_warning octal_read octal_write oread owrite read reciprocal "
         "remainder resize saturate scalb sfix_high sfix_low sfixed sfixed_high "
         "sfixed_low shift_left shift_right std_match to_01 to_binary_string to_bstring "
         "to_hex_string to_hstring to_integer to_octal_string to_ostring to_real to_sfix "
         "to_sfixed to_signed to_slv to_std_logic_vector to_std_ulogic_vector "
         "to_stdlogicvector to_stdulogicvector to_string to_sulv to_ufix to_ufixed "
         "to_unsigned to_ux01 to_x01 to_x01z u_sfixed u_ufixed ufix_high ufix_low ufixed "
         "ufixed_high ufixed_low unresolved_sfixed unresolved_ufixed write"},
        {"float_generic_pkg",
         "add binary_read binary_write bitstoreal boolean bread break_number bwrite "
         "classfp copysign divide dividebyp2 eq find_leftmost find_rightmost finite "
         "float float128 float32 float64 float_check_error float_denormalize "
         "float_exponent_width float_fraction_width float_guard_bits float_round_style "
         "fphdlsynth_or_real from_binary_string from_bstring from_hex_string "
         "from_hstring from_octal_string from_ostring from_string ge gt hex_read "
         "hex_write hread hwrite is_negative is_x isnan isx le logb lt mac maximum "
         "minimum modulo multiply nan nanfp natural ne neg_denormal neg_inf neg_inffp "
         "neg_normal neg_zero neg_zerofp nextafter no_warning normalize octal_read "
         "octal_write oread owrite pos_denormal pos_inf pos_inffp pos_normal pos_zero "
         "qnanfp quiet_nan read realtobits reciprocal remainder resize round_type scalb "
         "sqrt std_match subtract to_01 to_binary_string to_bstring to_float to_float128 "
         "to_float32 to_float64 to_hex_string to_hstring to_integer to_octal_string "
         "to_ostring to_real to_sfixed to_signed to_slv to_std_logic_vector "
         "to_std_ulogic_vector to_stdlogicvector to_stdulogicvector to_string to_sulv "
         "to_ufixed to_unsigned to_ux01 to_x01 to_x01z u_float u_float128 u_float32 "
         "u_float64 unordered unresolved_float unresolved_float128 unresolved_float32 "
         "unresolved_float64 valid_fpstate write zerofp"},
        {"float_pkg",
         "add binary_read binary_write bitstoreal boolean bread break_number bwrite "
         "classfp copysign divide dividebyp2 eq find_leftmost find_rightmost finite "
         "float float128 float32 float64 float_check_error float_denormalize "
         "float_exponent_width float_fraction_width float_guard_bits float_round_style "
         "fphdlsynth_or_real from_binary_string from_bstring from_hex_string "
         "from_hstring from_octal_string from_ostring from_string ge gt hex_read "
         "hex_write hread hwrite is_negative is_x isnan isx le logb lt mac maximum "
         "minimum modulo multiply nan nanfp natural ne neg_denormal neg_inf neg_inffp "
         "neg_normal neg_zero neg_zerofp nextafter no_warning normalize octal_read "
         "octal_write oread owrite pos_denormal pos_inf pos_inffp pos_normal pos_zero "
         "qnanfp quiet_nan read realtobits reciprocal remainder resize round_type scalb "
         "sqrt std_match subtract to_01 to_binary_string to_bstring to_float to_float128 "
         "to_float32 to_float64 to_hex_string to_hstring to_integer to_octal_string "
         "to_ostring to_real to_sfixed to_signed to_slv to_std_logic_vector "
         "to_std_ulogic_vector to_stdlogicvector to_stdulogicvector to_string to_sulv "
         "to_ufixed to_unsigned to_ux01 to_x01 to_x01z u_float u_float128 u_float32 "
         "u_float64 unordered unresolved_float unresolved_float128 unresolved_float32 "
         "unresolved_float64 valid_fpstate write zerofp"},
        {"math_complex", "arg cmplx complex complex_polar complex_to_polar conj cos cosh exp "
                         "get_principal_value log log10 log2 math_cbase_1 math_cbase_j math_czero "
                         "polar_to_complex positive_real principal_value sin sinh sqrt"},
        {"math_real",
         "arccos arccosh arcsin arcsinh arctan arctanh cbrt ceil cos cosh exp floor log "
         "log10 log2 math_1_over_e math_1_over_pi math_1_over_sqrt_2 math_2_pi "
         "math_3_pi_over_2 math_deg_to_rad math_e math_log10_of_e math_log2_of_e "
         "math_log_of_10 math_log_of_2 math_pi math_pi_over_2 math_pi_over_3 "
         "math_pi_over_4 math_rad_to_deg math_sqrt_2 math_sqrt_pi realmax realmin round "
         "sign sin sinh sqrt tan tanh trunc uniform"},
        {"numeric_bit",
         "binary_read binary_write bread bwrite falling_edge find_leftmost "
         "find_rightmost hex_read hex_write hread hwrite maximum minimum octal_read "
         "octal_write oread owrite read resize rising_edge rotate_left rotate_right "
         "shift_left shift_right signed to_binary_string to_bstring to_hex_string "
         "to_hstring to_integer to_octal_string to_ostring to_signed to_unsigned "
         "unsigned write"},
        {"numeric_bit_unsigned",
         "find_leftmost find_rightmost maximum minimum resize rotate_left rotate_right "
         "shift_left shift_right to_bit_vector to_bitvector to_bv to_integer"},
        {"numeric_std",
         "binary_read binary_write bread bwrite find_leftmost find_rightmost hex_read "
         "hex_write hread hwrite is_x maximum minimum octal_read octal_write oread "
         "owrite read resize rotate_left rotate_right shift_left shift_right signed "
         "std_match to_01 to_binary_string to_bstring to_hex_string to_hstring "
         "to_integer to_octal_string to_ostring to_signed to_unsigned to_ux01 to_x01 "
         "to_x01z u_signed u_unsigned unresolved_signed unresolved_unsigned unsigned "
         "write"},
        {"numeric_std_unsigned",
         "find_leftmost find_rightmost maximum minimum resize rotate_left rotate_right "
         "shift_left shift_right to_integer to_slv to_std_logic_vector "
         "to_std_ulogic_vector to_stdlogicvector to_stdulogicvector to_sulv"},
        {"reflection", ""},
        {"standard",
         "ack append_mode ascending bel bit bit_vector boolean boolean_vector bs c128 "
         "c129 c130 c131 c132 c133 c134 c135 c136 c137 c138 c139 c140 c141 c142 c143 "
         "c144 c145 c146 c147 c148 c149 c150 c151 c152 c153 c154 c155 c156 c157 c158 "
         "c159 can character cr dc1 dc2 dc3 dc4 deallocate del delay_length descending "
         "dle em endfile enq eot error esc etb etx failure falling_edge false ff "
         "file_canseek file_close file_logical_name file_mode file_open file_open_kind "
         "file_open_state file_open_status file_origin_begin file_origin_current "
         "file_origin_end file_origin_kind file_position file_rewind file_seek file_size "
         "file_state file_truncate flush foreign fs fsp gsp hr ht integer integer_vector "
         "lf maximum min minimum mode_error ms nak name_error natural note now ns nul "
         "open_ok positive ps range_direction read read_mode read_write_mode real "
         "real_vector rising_edge rsp sec severity_level si so soh state_closed "
         "state_open status_error string stx sub syn time time_vector to_binary_string "
         "to_bstring to_hex_string to_hstring to_octal_string to_ostring to_string true "
         "us usp vt warning write write_mode"},
        {"std_logic_1164",
         "binary_read binary_write bread bwrite falling_edge hex_read hex_write hread "
         "hwrite is_x octal_read octal_write oread owrite read resolved rising_edge "
         "std_logic std_logic_vector std_ulogic std_ulogic_vector to_01 to_binary_string "
         "to_bit to_bit_vector to_bitvector to_bstring to_bv to_hex_string to_hstring "
         "to_octal_string to_ostring to_slv to_std_logic_vector to_std_ulogic_vector "
         "to_stdlogicvector to_stdulogic to_stdulogicvector to_sulv to_ux01 to_x01 "
         "to_x01z ux01 ux01z write x01 x01z"},
        {"std_logic_arith",
         "conv_integer conv_signed conv_std_logic_vector conv_unsigned eq ext ge gt le "
         "lt ne shl shr sign_extend signed small_int std_ulogic_wired_and "
         "std_ulogic_wired_or sxt to_integer to_signed to_stdlogic to_stdlogicvector "
         "to_stdulogicvector to_unsigned unsigned zero_extend"},
        {"std_logic_misc",
         "and_reduce drive fun_buf3s fun_buf3sl fun_maj23 fun_mux2x1 fun_wiredx minomax "
         "nand_reduce nor_reduce or_reduce sense std_logic_vectortobit_vector "
         "std_ulogic_vectortobit_vector std_ulogictobit strength strength_map "
         "strength_map_z strn_w0h strn_wl1 strn_wlh strn_wlz strn_wzh strn_x01 strn_x0h "
         "strn_x0z strn_xl1 strn_xz1 xnor_reduce xor_reduce"},
        {"std_logic_signed", "conv_integer shl shr"},
        {"std_logic_textio", "hread hwrite oread owrite read write"},
        {"std_logic_unsigned", "conv_integer shl shr"},
        {"textio",
         "binary_read binary_write bread bwrite hex_read hex_write hread hwrite input "
         "justify left line line_vector never_waits octal_read octal_write oread output "
         "owrite read readline right side sread string_read string_write swrite tee text "
         "width write writeline"},
        {"vital_memory", ""},
        {"vital_primitives", ""},
        {"vital_timing", ""}};
    return names;
}

// Rules on names and statements, checked on the syntax tree as a body that is not called is
// not lowered. A name not declared here, or one the frontend provides, is accepted.

//! What a name denotes where it is used
struct NamedObject final {
    enum Class : uint8_t { OTHER, SIGNAL, VARIABLE, CONSTANT };
    Class cls = OTHER;
    bool formal = false;  // A subprogram parameter
    bool generic = false;  // A generic, whose value is not locally static
    vhdlnative::PortMode mode = vhdlnative::PortMode::IN;  // Of a formal
    std::size_t depth = 0;  // Declarative region that declares it
};

//! One declarative region
struct NameRegion final {
    const vhdlnative::SubprogramDecl* subp = nullptr;  // The subprogram it is the region of
    std::map<std::string, NamedObject> objects;
    std::multimap<std::string, const vhdlnative::SubprogramDecl*> subps;
};

//! A formal's class, with the default the mode gives it (IEEE 1076-2008 4.2.2.1)
vhdlnative::FormalDecl::Class formalClass(const vhdlnative::FormalDecl& formal) {
    using vhdlnative::FormalDecl;
    if (formal.cls != FormalDecl::CONSTANT) return formal.cls;
    return formal.mode == vhdlnative::PortMode::IN ? FormalDecl::CONSTANT : FormalDecl::VARIABLE;
}

using FlatFormals = std::vector<std::pair<std::string, const vhdlnative::FormalDecl*>>;

FlatFormals flatFormals(const vhdlnative::SubprogramDecl& subp) {
    FlatFormals out;
    for (const vhdlnative::FormalDecl& formal : subp.formals) {
        for (const auto& name : formal.names) out.emplace_back(name.first, &formal);
    }
    return out;
}

//! Whether a body repeats its declaration (IEEE 1076-2008 4.10). `in` or a class left out on
//! one side only, and `a, b : t` written as two, are let pass.
bool conforms(const vhdlnative::SubprogramDecl& decl, const vhdlnative::SubprogramDecl& body) {
    const FlatFormals a = flatFormals(decl);
    const FlatFormals b = flatFormals(body);
    return decl.kind == body.kind && decl.impure == body.impure
           && decl.returnType.mark == body.returnType.mark
           && std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) {
                  return x.first == y.first && formalClass(*x.second) == formalClass(*y.second)
                         && x.second->mode == y.second->mode
                         && x.second->type.mark == y.second->type.mark
                         && !x.second->init == !y.second->init;
              });
}

//! Check that a declarative part, continued by `bodyp` for a package, has a body for each
//! subprogram it declares. Counting them by name finds a missing one whatever the profiles.
//! A name with one declaration and one body must have the two conform.
void checkBodies(const std::vector<vhdlnative::SubprogramDecl>& subps,
                 const std::vector<vhdlnative::SubprogramDecl>* bodyp) {
    std::map<std::string, std::vector<const vhdlnative::SubprogramDecl*>> byName;
    for (const vhdlnative::SubprogramDecl& subp : subps) byName[subp.name].push_back(&subp);
    if (bodyp) {
        for (const vhdlnative::SubprogramDecl& subp : *bodyp) byName[subp.name].push_back(&subp);
    }
    for (const auto& entry : byName) {
        const auto& all = entry.second;
        const auto bodies = std::count_if(all.begin(), all.end(),
                                          [](const auto* subp) { return subp->hasBody; });
        if (2 * bodies < static_cast<std::ptrdiff_t>(all.size())) {
            all.front()->flp->v3error("VHDL: a declaration of subprogram '" + all.front()->spelling
                                      + "' has no body (IEEE 1076-2008 4.3).");
        } else if (all.size() == 2 && bodies == 1) {
            const auto& decl = *all[all[0]->hasBody];
            const auto& body = *all[!all[0]->hasBody];
            if (!conforms(decl, body)) {
                body.flp->v3error(
                    "VHDL: the body of subprogram '" + body.spelling
                    + "' does not conform to its declaration (IEEE 1076-2008 4.10).");
            }
        }
    }
}

class RuleChecker final {
    using Expr = vhdlnative::Expr;
    using Stmt = vhdlnative::Stmt;
    using Concurrent = vhdlnative::Concurrent;
    using SubprogramDecl = vhdlnative::SubprogramDecl;
    using FormalDecl = vhdlnative::FormalDecl;
    using PortMode = vhdlnative::PortMode;

    // What an actual is, as far as the class of a formal asks
    enum class Actual : uint8_t { UNKNOWN, SIGNAL, VARIABLE, NEITHER };

    std::vector<NameRegion> m_regions;  // Visible declarative regions, innermost last
    std::multimap<std::string, const SubprogramDecl*> m_packageSubps;  // Of all packages
    const SubprogramDecl* m_subp = nullptr;  // Innermost subprogram being checked
    std::size_t m_pureDepth = 0;  // Region of the pure function being checked, 0 for none
    bool m_inProcess = false;  // Within a process, however deeply

    void push() { m_regions.emplace_back(); }
    void pop() { m_regions.pop_back(); }

    void declare(const std::string& name, NamedObject object) {
        m_regions.back().objects.emplace(name, object);
    }
    void declare(const std::string& name, NamedObject::Class cls) {
        NamedObject object;
        object.cls = cls;
        object.depth = m_regions.size() - 1;
        declare(name, object);
    }
    void declareTypes(const std::vector<vhdlnative::TypeDecl>& types) {
        NameRegion& region = m_regions.back();
        NamedObject other;
        for (const vhdlnative::TypeDecl& type : types) {
            region.objects.emplace(type.name, other);
            for (const auto& literal : type.literals) region.objects.emplace(literal.first, other);
            for (const auto& unit : type.units) region.objects.emplace(unit.name, other);
        }
    }
    void declareDecls(const std::vector<vhdlnative::Decl>& decls) {
        using vhdlnative::Decl;
        for (const Decl& decl : decls) {
            if (decl.init) read(*decl.init);
            const NamedObject::Class cls = decl.kind == Decl::SIGNAL     ? NamedObject::SIGNAL
                                           : decl.kind == Decl::VARIABLE ? NamedObject::VARIABLE
                                           : decl.kind == Decl::CONSTANT ? NamedObject::CONSTANT
                                                                         : NamedObject::OTHER;
            for (const auto& name : decl.names) declare(name.first, cls);
        }
    }
    void declareGenerics(const std::vector<vhdlnative::GenericDecl>& generics) {
        for (const vhdlnative::GenericDecl& gen : generics) {
            for (const auto& name : gen.names) {
                NamedObject object;
                if (!gen.isType && !gen.isSubprogram) object.cls = NamedObject::CONSTANT;
                object.generic = true;
                object.depth = m_regions.size() - 1;
                declare(name.first, object);
            }
        }
    }
    void declarePorts(const std::vector<vhdlnative::PortDecl>& ports) {
        for (const vhdlnative::PortDecl& port : ports) {
            for (const auto& name : port.names) { declare(name.first, NamedObject::SIGNAL); }
        }
    }
    void declareAliases(const std::vector<vhdlnative::AliasDecl>& aliases) {
        for (const vhdlnative::AliasDecl& alias : aliases) {
            NamedObject object;  // An alias is what it renames
            const Expr* const basep
                = alias.hasSignature ? nullptr : baseName(alias.designator.get());
            if (const NamedObject* const targetp = basep ? lookup(basep->text) : nullptr) {
                object = *targetp;
            }
            if (!alias.hasSignature) declare(alias.name, object);
        }
    }
    void declareSubprograms(const std::vector<SubprogramDecl>& subps) {
        for (const SubprogramDecl& subp : subps) m_regions.back().subps.emplace(subp.name, &subp);
    }
    //! Check the bodies of the subprograms of the innermost region
    void subprograms(const std::vector<SubprogramDecl>& subps) {
        declareSubprograms(subps);
        for (const SubprogramDecl& subp : subps) subprogram(subp);
    }

    static const Expr* baseName(const Expr* exprp) {
        while (exprp
               && (exprp->kind == Expr::INDEX || exprp->kind == Expr::SLICE
                   || exprp->kind == Expr::SELECTED)) {
            exprp = exprp->a.get();
        }
        return exprp && exprp->kind == Expr::NAME ? exprp : nullptr;
    }
    //! The object a name denotes, null for a subprogram or a name not declared here
    const NamedObject* lookup(const std::string& name) const {
        for (auto it = m_regions.rbegin(); it != m_regions.rend(); ++it) {
            const auto found = it->objects.find(name);
            if (found != it->objects.end()) return &found->second;
            if (it->subps.count(name)) break;
        }
        return nullptr;
    }
    //! The subprograms a call of this name may be of
    std::vector<const SubprogramDecl*> candidates(const std::string& name) const {
        std::vector<const SubprogramDecl*> out;
        // Predefined subprograms have no declaration here, so a user's overload of one
        // of these says nothing about a call
        static const std::unordered_set<std::string> predefined = []() {
            std::unordered_set<std::string> names;
            for (const auto& package : predefinedNames()) {
                std::istringstream words{package.second};
                names.insert(std::istream_iterator<std::string>{words}, {});
            }
            return names;
        }();
        if (predefined.count(name) || lookup(name)) return out;
        const auto add = [&](const std::multimap<std::string, const SubprogramDecl*>& subps) {
            const auto range = subps.equal_range(name);
            for (auto it = range.first; it != range.second; ++it) out.push_back(it->second);
        };
        for (const NameRegion& region : m_regions) add(region.subps);
        add(m_packageSubps);
        return out;
    }
    bool waits(const SubprogramDecl& subp, std::set<const SubprogramDecl*>& seen) const {
        return seen.insert(&subp).second && waits(subp.body, seen);
    }
    bool waits(const std::vector<vhdlnative::StmtP>& stmts,
               std::set<const SubprogramDecl*>& seen) const {
        for (const vhdlnative::StmtP& stmtp : stmts) {
            if (!stmtp) continue;
            if (stmtp->kind == Stmt::WAIT) return true;
            if (stmtp->kind == Stmt::CALL) {
                const Expr& call = *stmtp->value;
                const std::string& name = call.a ? call.a->text : call.text;
                const auto cands = candidates(name);
                if (!cands.empty()
                    && std::all_of(cands.begin(), cands.end(), [&](const SubprogramDecl* subp) {
                           return waits(*subp, seen);
                       })) {
                    return true;
                }
            }
            if (waits(stmtp->body, seen)) return true;
            for (const auto& branch : stmtp->branches) {
                if (waits(branch.second, seen)) return true;
            }
            for (const auto& item : stmtp->caseItems) {
                if (waits(item.second, seen)) return true;
            }
        }
        return false;
    }

    //! A pure function references nothing variable declared outside it (IEEE 1076-2008 4.3)
    void checkPureReference(const Expr& name, const NamedObject& object) {
        if (object.depth >= m_pureDepth) return;
        if (object.cls != NamedObject::SIGNAL && object.cls != NamedObject::VARIABLE) return;
        name.flp->v3error(std::string{"VHDL: a pure function references "}
                          + (object.cls == NamedObject::SIGNAL ? "signal" : "variable") + " '"
                          + name.spelling
                          + "', which is declared outside it (IEEE 1076-2008 4.3).");
    }
    static bool isOutSignal(const NamedObject* objectp) {
        return objectp && objectp->formal && objectp->cls == NamedObject::SIGNAL
               && objectp->mode == PortMode::OUT;
    }
    //! A name whose value is used
    void readName(const Expr& name) {
        const NamedObject* const objectp = lookup(name.text);
        if (!objectp) return;
        checkPureReference(name, *objectp);
        if (isOutSignal(objectp)) {
            name.flp->v3error("VHDL: signal parameter '" + name.spelling
                              + "' of mode out cannot be read (IEEE 1076-2008 6.5.2).");
        }
    }
    //! The indexes and slice bounds of a designator, whose object itself is not read
    void readIndexes(const Expr& expr) {
        if (expr.kind == Expr::INDEX) {
            for (const auto& argp : expr.args) read(*argp);
        } else if (expr.kind == Expr::SLICE) {
            read(*expr.b);
            read(*expr.c);
        } else if (expr.kind != Expr::SELECTED) {
            return;
        }
        readIndexes(*expr.a);
    }
    //! Check an attribute that is a signal itself
    void signalAttribute(const Expr& expr) {
        const Expr* const basep = baseName(expr.a.get());
        const NamedObject* const objectp = basep ? lookup(basep->text) : nullptr;
        if (objectp && objectp->formal && objectp->cls == NamedObject::SIGNAL) {
            expr.flp->v3error("VHDL: attribute '" + expr.text
                              + "' of a signal parameter (IEEE 1076-2008 6.5.2).");
        }
        const std::function<bool(const Expr&)> isStatic = [&](const Expr& part) {
            if (part.kind == Expr::NAME) {
                const NamedObject* const namep = lookup(part.text);
                return !namep
                       || (!namep->formal && namep->cls != NamedObject::SIGNAL
                           && namep->cls != NamedObject::VARIABLE);
            }
            return (!part.a || isStatic(*part.a)) && (!part.b || isStatic(*part.b));
        };
        if (!expr.args.empty() && !isStatic(*expr.args[0])) {
            expr.flp->v3error("VHDL: parameter of attribute '" + expr.text
                              + "' is not static (IEEE 1076-2008 16.2.4).");
        }
    }
    void read(const Expr& expr) {
        switch (expr.kind) {
        case Expr::EXTERNAL: return;
        case Expr::NAME:
            readName(expr);
            call(expr, false);
            return;
        case Expr::CALL: call(expr, false); return;
        case Expr::INDEX:
            // Only purity asks more of a function call than reading its parts
            if (m_pureDepth && expr.a->kind == Expr::NAME && !candidates(expr.a->text).empty()) {
                call(expr, false);
                return;
            }
            break;
        case Expr::ATTR: {
            // Only these use the value of their prefix
            static const std::set<std::string> values{"active",        "delayed",    "driving",
                                                      "driving_value", "event",      "last_active",
                                                      "last_event",    "last_value", "quiet",
                                                      "stable",        "transaction"};
            if (expr.text == "delayed" || expr.text == "quiet" || expr.text == "stable"
                || expr.text == "transaction") {
                signalAttribute(expr);
            }
            if (values.count(expr.text)) {
                // An `out` signal parameter has a driver to ask about (IEEE 1076-2008 6.5.2)
                const Expr* const basep = baseName(expr.a.get());
                if ((expr.text == "driving" || expr.text == "driving_value") && basep
                    && isOutSignal(lookup(basep->text))) {
                    readIndexes(*expr.a);
                } else {
                    read(*expr.a);
                }
            }
            for (const auto& argp : expr.args) {
                if (argp) read(*argp);
            }
            return;
        }
        default: break;
        }
        if (expr.a) read(*expr.a);
        if (expr.b) read(*expr.b);
        if (expr.c) read(*expr.c);
        for (const auto& argp : expr.args) {
            if (argp) read(*argp);
        }
    }

    Actual classOf(const Expr& expr) const {
        switch (expr.kind) {
        case Expr::NAME:
        case Expr::INDEX:
        case Expr::SLICE:
        case Expr::SELECTED: break;
        case Expr::ATTR:
        case Expr::CALL:
        case Expr::EXTERNAL:
        case Expr::UNAFFECTED: return Actual::UNKNOWN;
        default: return Actual::NEITHER;
        }
        const Expr* const basep = baseName(&expr);
        const NamedObject* const objectp = basep ? lookup(basep->text) : nullptr;
        if (!objectp) return Actual::UNKNOWN;
        switch (objectp->cls) {
        case NamedObject::SIGNAL: return Actual::SIGNAL;
        case NamedObject::VARIABLE: return Actual::VARIABLE;
        case NamedObject::CONSTANT: return Actual::NEITHER;
        default: return Actual::UNKNOWN;
        }
    }
    //! Whether an expression depends on a signal or a variable, so is not static
    bool usesObject(const Expr& expr) const {
        if (expr.kind == Expr::NAME) {
            const NamedObject* const objectp = lookup(expr.text);
            return objectp
                   && (objectp->cls == NamedObject::SIGNAL
                       || objectp->cls == NamedObject::VARIABLE);
        }
        if (expr.kind != Expr::ATTR && expr.a && usesObject(*expr.a)) return true;
        if ((expr.b && usesObject(*expr.b)) || (expr.c && usesObject(*expr.c))) return true;
        return std::any_of(expr.args.begin(), expr.args.end(),
                           [&](const auto& argp) { return argp && usesObject(*argp); });
    }
    bool staticName(const Expr& expr) const {
        if (expr.kind == Expr::INDEX) {
            for (const auto& argp : expr.args) {
                if (usesObject(*argp)) return false;
            }
        } else if (expr.kind == Expr::SLICE) {
            if (usesObject(*expr.b) || usesObject(*expr.c)) return false;
        } else if (expr.kind != Expr::SELECTED) {
            return true;
        }
        return staticName(*expr.a);
    }

    //! A call, or a name that may be a call without parameters
    void call(const Expr& expr, bool procedure) {
        const Expr* const prefixp = expr.kind == Expr::NAME ? &expr : expr.a.get();
        const std::string& name
            = prefixp && prefixp->kind == Expr::NAME ? prefixp->text : expr.text;
        std::vector<const Expr*> actuals;
        if (expr.kind != Expr::NAME) {
            for (const vhdlnative::ExprP& argp : expr.args) actuals.push_back(argp.get());
        }
        if (prefixp && prefixp->kind != Expr::NAME) read(*prefixp);
        // Outside a pure function a function call only reads; skip matching its overloads
        if (!procedure && !m_pureDepth) {
            for (const Expr* const actualp : actuals) {
                if (actualp) read(*actualp);
            }
            return;
        }
        const auto formalName = [&](std::size_t i) {
            return i < expr.formalNames.size() ? expr.formalNames[i] : std::string{};
        };
        // The candidates these actuals fit, and the formal each gives each actual
        std::vector<const SubprogramDecl*> subps;
        std::vector<std::vector<const FormalDecl*>> formals;
        for (const SubprogramDecl* const subp : candidates(name)) {
            const FlatFormals flat = flatFormals(*subp);
            std::vector<const FormalDecl*> matched;
            for (std::size_t i = 0; i < actuals.size(); ++i) {
                const std::string formal = formalName(i);
                for (std::size_t f = 0; f < flat.size(); ++f) {
                    if (formal.empty() ? f != i : flat[f].first != formal) continue;
                    matched.push_back(flat[f].second);
                    break;
                }
            }
            if (matched.size() != actuals.size()) continue;
            subps.push_back(subp);
            formals.push_back(std::move(matched));
        }
        const auto all = [&](auto pred) {
            return !subps.empty() && std::all_of(subps.begin(), subps.end(), pred);
        };
        if (m_pureDepth && all([](const SubprogramDecl* subp) { return subp->impure; })) {
            expr.flp->v3error("VHDL: a pure function calls impure function '" + name
                              + "' (IEEE 1076-2008 4.3).");
        }
        const bool inFunction = m_subp && m_subp->kind == SubprogramDecl::FUNCTION;
        if (procedure && inFunction && all([&](const SubprogramDecl* subp) {
                std::set<const SubprogramDecl*> seen;
                return waits(*subp, seen);
            })) {
            expr.flp->v3error("VHDL: a function calls procedure '" + name
                              + "', which has a wait statement (IEEE 1076-2008 10.2).");
        }
        for (std::size_t i = 0; i < actuals.size(); ++i) {
            const Expr* const actualp = actuals[i];
            if (!actualp) continue;
            const auto allFormals = [&](FormalDecl::Class cls) {
                return procedure && !formals.empty()
                       && std::all_of(formals.begin(), formals.end(), [&](const auto& matched) {
                              return formalClass(*matched[i]) == cls;
                          });
            };
            const Actual actual = classOf(*actualp);
            if (allFormals(FormalDecl::SIGNAL)) {
                if (actual == Actual::VARIABLE || actual == Actual::NEITHER) {
                    actualp->flp->v3error("VHDL: the actual of a signal parameter of '" + name
                                          + "' is not a signal (IEEE 1076-2008 4.2.2.1).");
                } else if (actual == Actual::SIGNAL && !staticName(*actualp)) {
                    actualp->flp->v3error("VHDL: the actual of a signal parameter of '" + name
                                          + "' is not a static name (IEEE 1076-2008 4.2.2.3).");
                }
            } else if (allFormals(FormalDecl::VARIABLE)
                       && (actual == Actual::SIGNAL || actual == Actual::NEITHER)) {
                actualp->flp->v3error("VHDL: the actual of a variable parameter of '" + name
                                      + "' is not a variable (IEEE 1076-2008 4.2.2.1).");
            }
            // An `out` signal parameter may be passed on to another `out` one
            const Expr* const basep = baseName(actualp);
            const bool mayBeOut
                = formals.empty()
                  || std::any_of(formals.begin(), formals.end(), [&](const auto& matched) {
                         return matched[i]->mode != PortMode::IN;
                     });
            if (mayBeOut && basep && isOutSignal(lookup(basep->text))) {
                readIndexes(*actualp);
            } else {
                read(*actualp);
            }
        }
    }

    //! An assignment target; `seen` collects the names of an aggregate one
    void target(const Expr& expr, NamedObject::Class want, bool force,
                std::set<std::string>* seenp = nullptr) {
        if (expr.kind == Expr::AGG_POSITIONAL || expr.kind == Expr::AGG_NAMED) {
            std::set<std::string> seen;
            for (const auto& argp : expr.args) {
                target(*argp, want, force, seenp ? seenp : &seen);
            }
            return;
        }
        if (expr.kind == Expr::PAREN) {
            target(*expr.a, want, force, seenp);
            return;
        }
        readIndexes(expr);
        const Expr* const basep = baseName(&expr);
        if (!basep) return;
        const bool signal = want == NamedObject::SIGNAL;
        const std::string clause = signal ? "10.5.2.1" : "10.6.2.1";
        if (seenp && expr.kind == Expr::NAME && !seenp->insert(expr.text).second) {
            expr.flp->v3error("VHDL: '" + expr.spelling
                              + "' is assigned twice in one aggregate "
                                "target (IEEE 1076-2008 "
                              + clause + ").");
        }
        const NamedObject* const objectp = lookup(basep->text);
        if (!objectp) {
            // An expanded name of a formal starts with its subprogram's name
            for (const NameRegion& region : m_regions) {
                if (region.subp && region.subp->name == basep->text) return;
            }
        } else {
            checkPureReference(*basep, *objectp);
            const NamedObject::Class cls = objectp->cls;
            if (cls == NamedObject::OTHER) return;
            // Outside a subprogram the lowering reports an assignment to a constant, but not
            // to a generic of an entity that is not elaborated
            if (cls == NamedObject::CONSTANT && !m_subp && !objectp->generic) return;
            if (objectp->formal && objectp->mode == PortMode::IN && !force
                && (cls == want || cls == NamedObject::CONSTANT)) {
                basep->flp->v3error(std::string{"VHDL: cannot assign to "}
                                    + (expr.kind == Expr::NAME ? "" : "an element of ") + "'"
                                    + basep->spelling + "', an in parameter (IEEE 1076-2008 "
                                    + clause + ").");
                return;
            }
            if (cls != want) {
                basep->flp->v3error("VHDL: target '" + basep->spelling + "' of a "
                                    + (signal ? "signal" : "variable") + " assignment is not a "
                                    + (signal ? "signal" : "variable") + " (IEEE 1076-2008 "
                                    + clause + ").");
                return;
            }
            if (objectp->formal) return;
        }
        if (!signal || force || m_inProcess || !m_subp
            || m_subp->kind != SubprogramDecl::PROCEDURE) {
            return;
        }
        basep->flp->v3error("VHDL: procedure '" + m_subp->spelling
                            + "' outside a process assigns '" + basep->spelling
                            + "', which is not its formal parameter (IEEE 1076-2008 10.5.2.2).");
    }

    //! A generic as a choice, alone or in an operation, is not locally static
    void checkStaticChoice(const Expr& expr) const {
        if (expr.kind == Expr::NAME) {
            const NamedObject* const objectp = lookup(expr.text);
            if (objectp && objectp->generic) {
                expr.flp->v3error("VHDL: choice '" + expr.spelling
                                  + "' is not locally static (IEEE 1076-2008 10.9).");
            }
        } else if (expr.kind == Expr::PAREN || expr.kind == Expr::UNARY
                   || expr.kind == Expr::BINARY) {
            checkStaticChoice(*expr.a);
            if (expr.b) checkStaticChoice(*expr.b);
        } else if (expr.kind == Expr::SLICE && !expr.a) {  // A range
            checkStaticChoice(*expr.b);
            checkStaticChoice(*expr.c);
        }
    }

    //! Choices written the same way are the same value, whatever the generics
    static void checkDuplicateChoices(const Stmt& stmt) {
        std::set<std::string> seen;
        for (const auto& item : stmt.caseItems) {
            for (const auto& choicep : item.first) {
                const Expr& choice = *choicep;
                std::string key;
                if (choice.kind == Expr::NAME) {
                    key = "n" + choice.text;
                } else if (choice.kind == Expr::INT_LIT) {
                    key = "i" + std::to_string(choice.intValue);
                } else if (choice.kind == Expr::CHAR_LIT) {
                    key = std::string{"c"} + choice.charValue;
                } else if (choice.kind == Expr::STRING_LIT) {
                    key = "s" + choice.spelling;
                }
                if (!key.empty() && !seen.insert(key).second) {
                    choice.flp->v3error(
                        "VHDL: duplicate choice in a case statement (IEEE 1076-2008 10.9).");
                }
            }
        }
    }

    void statements(const std::vector<vhdlnative::StmtP>& stmts) {
        for (const vhdlnative::StmtP& stmtp : stmts) {
            if (stmtp) statement(*stmtp);
        }
    }
    void statement(const Stmt& stmt) {
        const bool force = stmt.force != Stmt::FORCE_NONE;
        switch (stmt.kind) {
        case Stmt::ASSIGN: target(*stmt.target, NamedObject::SIGNAL, force); break;
        case Stmt::VAR_ASSIGN: target(*stmt.target, NamedObject::VARIABLE, force); break;
        case Stmt::CALL: call(*stmt.value, true); return;
        case Stmt::WAIT:
            // In a procedure that a function calls, the call is what gets reported
            if (m_subp && m_subp->kind == SubprogramDecl::FUNCTION) {
                stmt.flp->v3error(
                    "VHDL: a function cannot have a wait statement (IEEE 1076-2008 10.2).");
            }
            break;
        case Stmt::RETURN:
            if (!m_subp) {
                stmt.flp->v3error("VHDL: return outside a subprogram (IEEE 1076-2008 10.13).");
            } else if (m_subp->kind == SubprogramDecl::FUNCTION && !stmt.value) {
                stmt.flp->v3error(
                    "VHDL: return in a function needs a value (IEEE 1076-2008 10.13).");
            } else if (m_subp->kind == SubprogramDecl::PROCEDURE && stmt.value) {
                stmt.flp->v3error(
                    "VHDL: return in a procedure cannot have a value (IEEE 1076-2008 10.13).");
            }
            break;
        case Stmt::CASE:
            if (m_subp) checkDuplicateChoices(stmt);
            for (const auto& item : stmt.caseItems) {
                for (const auto& choicep : item.first) checkStaticChoice(*choicep);
            }
            break;
        default: break;
        }
        for (const Expr* const exprp :
             {stmt.value.get(), stmt.selector.get(), stmt.delay.get(), stmt.message.get(),
              stmt.severityExpr.get(), stmt.b.get(), stmt.c.get()}) {
            if (exprp) read(*exprp);
        }
        if (stmt.delays.reject) read(*stmt.delays.reject);
        for (const vhdlnative::Waveform& waveform : stmt.delays.waveforms) {
            if (waveform.after) read(*waveform.after);
            for (const auto& element : waveform.more) {
                read(*element.first);
                if (element.second) read(*element.second);
            }
        }
        for (const vhdlnative::ExprP& itemp : stmt.waitItems) read(*itemp);
        for (const auto& branch : stmt.branches) {
            if (branch.first) read(*branch.first);
            statements(branch.second);
        }
        for (const auto& item : stmt.caseItems) statements(item.second);
        if (stmt.kind == Stmt::FOR) {
            push();
            declare(stmt.loopVar, NamedObject::CONSTANT);
            statements(stmt.body);
            pop();
        } else {
            statements(stmt.body);
        }
    }

    void subprogram(const SubprogramDecl& subp) {
        const SubprogramDecl* const outerp = m_subp;
        const std::size_t outerPure = m_pureDepth;
        const bool function = subp.kind == SubprogramDecl::FUNCTION;
        push();
        m_regions.back().subp = &subp;
        m_subp = &subp;
        // A procedure nested in a pure function counts only once it is called, so let it be
        m_pureDepth = function && !subp.impure ? m_regions.size() - 1 : 0;
        for (const FormalDecl& formal : subp.formals) {
            // An impure function of VHDL-2019 may have any mode
            if (function && !subp.impure
                && (formal.mode != PortMode::IN || formal.cls == FormalDecl::VARIABLE)) {
                formal.flp->v3error("VHDL: a parameter of pure function '" + subp.spelling
                                    + "' must be a constant, signal or file of mode in "
                                      "(IEEE 1076-2008 4.2.2.1).");
            }
            const FormalDecl::Class cls = formalClass(formal);
            NamedObject object;
            object.cls = cls == FormalDecl::SIGNAL     ? NamedObject::SIGNAL
                         : cls == FormalDecl::VARIABLE ? NamedObject::VARIABLE
                                                       : NamedObject::CONSTANT;
            object.formal = true;
            object.mode = formal.mode;
            object.depth = m_regions.size() - 1;
            for (const auto& name : formal.names) declare(name.first, object);
        }
        declareTypes(subp.types);
        declareDecls(subp.decls);
        declareAliases(subp.aliases);
        checkBodies(subp.subprograms, nullptr);
        subprograms(subp.subprograms);
        statements(subp.body);
        pop();
        m_subp = outerp;
        m_pureDepth = outerPure;
    }

    void process(const vhdlnative::Process& proc) {
        push();
        m_inProcess = true;
        declareTypes(proc.types);
        declareDecls(proc.decls);
        declareAliases(proc.aliases);
        checkBodies(proc.subprograms, nullptr);
        subprograms(proc.subprograms);
        statements(proc.body);
        m_inProcess = false;
        pop();
    }
    void concurrents(const std::vector<std::unique_ptr<Concurrent>>& stmts) {
        for (const std::unique_ptr<Concurrent>& stmtp : stmts) {
            if (stmtp) concurrent(*stmtp);
        }
    }
    void concurrent(const Concurrent& stmt) {
        switch (stmt.kind) {
        case Concurrent::PROCESS: process(*stmt.process); return;
        case Concurrent::CALL: call(*stmt.value, true); return;
        case Concurrent::ASSIGN:
        case Concurrent::COND_ASSIGN:
        case Concurrent::SEL_ASSIGN: target(*stmt.target, NamedObject::SIGNAL, false); return;
        case Concurrent::GEN_FOR:
        case Concurrent::BLOCK:
            push();
            if (stmt.kind == Concurrent::GEN_FOR) { declare(stmt.loopVar, NamedObject::CONSTANT); }
            declareGenerics(stmt.generics);
            declarePorts(stmt.ports);
            declareTypes(stmt.types);
            declareDecls(stmt.decls);
            declareAliases(stmt.aliases);
            checkBodies(stmt.subprograms, nullptr);
            subprograms(stmt.subprograms);
            concurrents(stmt.body);
            pop();
            return;
        case Concurrent::GEN_IF:
            for (const vhdlnative::GenBranch& branch : stmt.branches) {
                push();
                declareTypes(branch.types);
                declareDecls(branch.decls);
                declareAliases(branch.aliases);
                checkBodies(branch.subprograms, nullptr);
                subprograms(branch.subprograms);
                concurrents(branch.stmts);
                pop();
            }
            return;
        default: return;
        }
    }

    void entityRegion(const vhdlnative::EntityUnit& entity) {
        push();
        declareGenerics(entity.generics);
        declarePorts(entity.ports);
        declareTypes(entity.types);
        declareDecls(entity.decls);
        declareAliases(entity.aliases);
        declareSubprograms(entity.subprograms);
    }

public:
    void check(const vhdlnative::DesignLibrary& library) {
        push();  // Region 0: nothing, so that no function has depth 0
        std::map<std::string, const vhdlnative::PackageUnit*> specs;
        for (const vhdlnative::PackageUnit& pkg : library.packages) {
            if (!pkg.isBody) specs.emplace(pkg.name, &pkg);
            for (const SubprogramDecl& subp : pkg.subprograms) {
                m_packageSubps.emplace(subp.name, &subp);
            }
        }
        for (const vhdlnative::PackageUnit& pkg : library.packages) {
            const auto it = specs.find(pkg.name);
            const vhdlnative::PackageUnit* const specp
                = pkg.isBody && it != specs.end() ? it->second : nullptr;
            push();
            if (specp) {
                checkBodies(specp->subprograms, &pkg.subprograms);
                declareGenerics(specp->generics);
                declareTypes(specp->types);
                declareDecls(specp->decls);
                declareAliases(specp->aliases);
            }
            declareGenerics(pkg.generics);
            declareTypes(pkg.types);
            declareDecls(pkg.decls);
            declareAliases(pkg.aliases);
            subprograms(pkg.subprograms);
            pop();
        }
        // The body of a subprogram that an entity declares may be in its architecture
        std::map<std::string, const vhdlnative::EntityUnit*> entities;
        for (const vhdlnative::EntityUnit& entity : library.entities) {
            entities.emplace(entity.name, &entity);
            entityRegion(entity);
            for (const SubprogramDecl& subp : entity.subprograms) subprogram(subp);
            concurrents(entity.stmts);
            pop();
        }
        for (const vhdlnative::Architecture& arch : library.archs) {
            const auto it = entities.find(arch.entityName);
            if (it != entities.end()) entityRegion(*it->second);
            push();
            declareTypes(arch.types);
            declareDecls(arch.decls);
            declareAliases(arch.aliases);
            checkBodies(arch.subprograms, nullptr);
            subprograms(arch.subprograms);
            concurrents(arch.stmts);
            pop();
            if (it != entities.end()) pop();
        }
        pop();
    }
};

//######################################################################
// Names, checked on the events of the parser as they cover code that is never elaborated

//! Checks that each name is declared, before its use and once in its declarative region
//! (IEEE 1076-2008 12.3). A name that may be visible in a way not modelled here is accepted.
class NameCheck final {
    using NameClass = vhdlnative::NameClass;
    using ScopeEvent = vhdlnative::ScopeEvent;
    using ScopeUnit = vhdlnative::ScopeUnit;
    using NameList = std::vector<std::string>;

    // TYPES
    struct Entry final {
        uint32_t classes;  // Bit of each NameClass declared with the name
        std::size_t at;  // Event of the first declaration
        std::string typeName;  // Type of the last enumeration literal
    };
    using Names = std::unordered_map<std::string, Entry>;
    //! The declarations that a package makes visible
    struct Package final {
        std::vector<const Names*> declared;  // Of each analyzed package of the name
        std::unordered_set<std::string> predefined;  // Of a predefined one
        bool known = false;  // Its declarations are known
        bool has(const std::string& name) const {
            return !known || predefined.count(name)
                   || std::any_of(declared.begin(), declared.end(),
                                  [&](const Names* namesp) { return namesp->count(name); });
        }
    };
    struct Use final {
        const Package* packagep;  // Null for the units of a library
        std::string item;  // Or "all"
    };
    struct Region final {
        const ScopeUnit* unitp;  // Unit it is in
        Region* parentp;  // Enclosing region
        bool loop;  // Loop statement, whose labels are declared outside of it
        Names names;
        std::vector<Use> uses;  // Use clauses passed so far
        bool opaque = false;  // A use clause here is not understood, so any name may be visible
    };

    // STATE
    const vhdlnative::DesignLibrary& m_library;
    std::deque<Region> m_regions;
    // The regions of each unit in source order; the first holds its context clause
    std::map<const ScopeUnit*, std::vector<Region*>> m_unitRegions;
    std::map<std::string, Region*> m_entities;  // Region of each entity
    std::map<std::string, Region*> m_packageRegions;  // Region of each package
    std::map<std::string, const ScopeUnit*> m_contexts;
    std::unordered_map<std::string, NameClass> m_units;  // All design units: PACKAGE or NONE
    std::map<std::string, Package> m_packages;  // By name, see package()
    const Package& m_standard = package("standard");  // Visible in every unit
    std::unordered_set<std::string> m_literals;  // Every enumeration literal and physical unit
    bool m_importsOne = false;  // An alias or a use clause may import the literals of a type
    const ScopeUnit* m_unitp = nullptr;  // Unit being checked
    std::size_t m_at = 0;  // Its current event

    // METHODS
    static constexpr uint32_t bit(NameClass cls) { return 1U << static_cast<uint32_t>(cls); }
    static constexpr uint32_t OVERLOADABLE
        = 1U << static_cast<uint32_t>(NameClass::FUNCTION)
          | 1U << static_cast<uint32_t>(NameClass::PROCEDURE)
          | 1U << static_cast<uint32_t>(NameClass::LITERAL)
          | 1U << static_cast<uint32_t>(NameClass::OVERLOAD_ALIAS);

    void declare(Region* regionp, const ScopeEvent& event, std::size_t at) {
        if (event.cls == NameClass::LABEL) {
            while (regionp->loop) regionp = regionp->parentp;
        }
        const bool literal = event.cls == NameClass::LITERAL;
        if (literal || event.cls == NameClass::UNIT) m_literals.insert(event.names[0]);
        if (event.cls == NameClass::ALIAS) m_importsOne = true;
        const std::string typeName = literal ? event.names[1] : "";
        const auto pair
            = regionp->names.emplace(event.names[0], Entry{bit(event.cls), at, typeName});
        if (pair.second) return;
        Entry& entry = pair.first->second;
        if (event.cls == NameClass::LIBRARY) {  // May repeat, or have the name of the unit
            entry.classes |= bit(event.cls);
            return;
        }
        if (!((entry.classes | bit(event.cls)) & ~OVERLOADABLE)
            && !(literal && entry.typeName == typeName)) {
            entry.classes |= bit(event.cls);
            entry.typeName = typeName;
            return;
        }
        event.flp->v3error("VHDL: '" + event.names[0]
                           + "' is already declared in this region (IEEE 1076-2008 12.3).");
    }

    //! Collect the declarations of a unit into its regions
    void collect(const ScopeUnit& unit) {
        std::vector<Region*>& regions = m_unitRegions[&unit];
        const auto open = [&](Region* parentp, bool loop) {
            m_regions.push_back(Region{&unit, parentp, loop, {}, {}});
            regions.push_back(&m_regions.back());
            return regions.back();
        };
        Region* regionp = open(nullptr, false);
        const bool package = unit.kind == ScopeUnit::PACKAGE
                             || unit.kind == ScopeUnit::PACKAGE_BODY
                             || unit.kind == ScopeUnit::PACKAGE_INSTANCE;
        const NameClass cls = package ? NameClass::PACKAGE : NameClass::NONE;
        regionp->names.emplace(unit.name, Entry{bit(cls), 0, ""});
        for (std::size_t at = 0; at < unit.events.size(); ++at) {
            const ScopeEvent& event = unit.events[at];
            if (event.kind == ScopeEvent::OPEN) {
                regionp = open(regionp, event.cls == NameClass::LABEL);
            } else if (event.kind == ScopeEvent::CLOSE) {
                regionp = regionp->parentp;
            } else if (event.kind == ScopeEvent::DECLARE) {
                declare(regionp, event, at);
            } else if (event.kind == ScopeEvent::USE && event.names.back() != "all") {
                m_importsOne = true;
            }
        }
        if (unit.kind == ScopeUnit::CONTEXT) m_contexts.emplace(unit.name, &unit);
        if (unit.kind == ScopeUnit::ENTITY) m_entities.emplace(unit.name, regions.at(1));
        if (unit.kind == ScopeUnit::PACKAGE) m_packageRegions.emplace(unit.name, regions.at(1));
        if (unit.primary.empty()) m_units.emplace(unit.name, cls);
    }

    //! The declarations of a package, which may be an instance of another one
    const Package& package(const std::string& name) {
        const auto known = m_packages.find(name);
        if (known != m_packages.end()) return known->second;
        Package& package = m_packages[name];
        std::set<std::string> done;
        NameList work{name};
        while (!work.empty()) {
            const std::string base = work.back();
            work.pop_back();
            if (!done.insert(base).second) continue;
            for (const vhdlnative::PackageInstance& inst : m_library.packageInstances) {
                if (inst.name == base) work.push_back(inst.baseName);
            }
            const auto regionIt = m_packageRegions.find(base);
            if (regionIt != m_packageRegions.end()) {
                package.declared.push_back(&regionIt->second->names);
                package.known = true;
            }
            const auto& predefined = predefinedNames();
            const auto it = predefined.find(base);
            if (it == predefined.end()) continue;
            std::istringstream words{it->second};
            std::string word;
            while (words >> word) package.predefined.insert(word);
            package.known |= !package.predefined.empty();
        }
        return package;
    }

    //! The classes a name may have at the current event, zero if it is not visible
    uint32_t find(const Region* regionp, const std::string& name) {
        for (const Region* rp = regionp; rp; rp = rp->parentp) {
            const auto it = rp->names.find(name);
            if (it != rp->names.end() && visible(*rp, it->second)) return it->second.classes;
        }
        if (name == "std" || name == "work") return bit(NameClass::LIBRARY);
        if (m_standard.has(name)) return bit(NameClass::NONE);
        for (const Region* rp = regionp; rp; rp = rp->parentp) {
            if (rp->opaque) return bit(NameClass::NONE);
            for (const Use& use : rp->uses) {
                if (use.item != "all" && use.item != name) continue;
                if (use.packagep) {
                    if (use.packagep->has(name)) return bit(NameClass::NONE);
                } else {
                    const auto it = m_units.find(name);
                    if (it != m_units.end()) return bit(it->second);
                }
            }
        }
        return 0;
    }
    //! A declaration is visible from its end on, a label in the whole region
    bool visible(const Region& region, const Entry& entry) const {
        return entry.classes != bit(NameClass::FIELD)
               && (region.unitp != m_unitp || entry.at < m_at
                   || (entry.classes & bit(NameClass::LABEL)));
    }

    void unknown(const Region* regionp, const ScopeEvent& event) {
        const std::string& name = event.names[0];
        if (vhdlnative::isReservedWord(name)) return;  // `open` or `others` as an operand
        for (const Region* rp = regionp; rp; rp = rp->parentp) {
            const auto it = rp->names.find(name);
            if (it != rp->names.end() && it->second.classes != bit(NameClass::FIELD)) {
                event.flp->v3error("VHDL: '" + event.spelling
                                   + "' is used before its declaration (IEEE 1076-2008 12.3).");
                return;
            }
        }
        if (m_importsOne && m_literals.count(name)) return;
        event.flp->v3error("VHDL: unknown identifier '" + event.spelling + "'.");
    }

    //! Whether a name is no operator symbol, which a type may declare implicitly
    static bool isIdentifier(const std::string& name) {
        return name[0] == '\\'
               || (std::isalpha(static_cast<unsigned char>(name[0]))
                   && !vhdlnative::isReservedWord(name));
    }

    //! Check that a package declares a name selected from it
    void checkMember(const ScopeEvent& event, const std::string& name, const std::string& member) {
        // A type declares operators, and subprograms such as to_string, implicitly
        if (!isIdentifier(member) || member == "all" || m_standard.has(member)
            || m_literals.count(member) || package(name).has(member)) {
            return;
        }
        event.flp->v3error("VHDL: package '" + name + "' does not declare '" + member
                           + "' (IEEE 1076-2008 12.3).");
    }

    //! Check a name whose prefix may be a library or a package
    void refer(const Region* regionp, const ScopeEvent& event) {
        const NameList& names = event.names;
        if (!isIdentifier(names[0])) return;
        const uint32_t classes = find(regionp, names[0]);
        if (!classes) {
            unknown(regionp, event);
        } else if (names.size() > 1 && classes == bit(NameClass::PACKAGE)) {
            checkMember(event, names[0], names[1]);
        } else if (names.size() > 1 && classes == bit(NameClass::LIBRARY)) {
            const auto it = m_units.find(names[1]);
            if (it == m_units.end()
                || (event.kind == ScopeEvent::ENTITY && !m_entities.count(names[1]))) {
                event.flp->v3error("VHDL: design unit '" + names[1]
                                   + "' was not analyzed (IEEE 1076-2008 13.5).");
            } else if (names.size() > 2 && it->second == NameClass::PACKAGE) {
                checkMember(event, names[1], names[2]);
            }
        }
    }

    //! Add a use clause to a region, and report what it does not find if the clause is written
    //! there
    void use(Region* regionp, const ScopeEvent& event, bool report) {
        const NameList& names = event.names;
        uint32_t classes = find(regionp, names[0]);
        if (!classes) {
            // The clauses of a context declaration have no scope (IEEE 1076-2008 13.4)
            if (report && m_unitp->kind != ScopeUnit::CONTEXT) {
                event.flp->v3error("VHDL: '" + names[0] + "' is not a visible library or package"
                                   + "; a library clause may be missing (IEEE 1076-2008 13.2).");
                regionp->names.emplace(names[0], Entry{bit(NameClass::LIBRARY), 0, ""});
            }
            classes = bit(NameClass::LIBRARY);
        }
        std::size_t item = 1;
        if (classes & bit(NameClass::LIBRARY)) {
            if (names[1] != "all" && !m_units.count(names[1])) {
                if (report) {
                    event.flp->v3error("VHDL: design unit '" + names[1]
                                       + "' was not analyzed (IEEE 1076-2008 13.5).");
                }
                regionp->opaque = true;
                return;
            }
            if (names.size() == 2) {
                regionp->uses.push_back(Use{nullptr, names[1]});
                return;
            }
            item = 2;
        } else if (classes != bit(NameClass::PACKAGE)) {
            regionp->opaque = true;  // Hidden by another declaration, or from an unknown package
            return;
        }
        const std::string& name = names[item - 1];
        if (report) checkMember(event, name, names[item]);
        regionp->uses.push_back(Use{&package(name), names[item]});
    }

    //! Add the clauses of a context declaration to the region of a unit's context clause
    void expandContext(Region* regionp, const NameList& names, std::set<std::string>& done) {
        const std::vector<vhdlnative::UseClause> uses = ieeeContextUses(names);
        for (const vhdlnative::UseClause& clause : uses) {
            regionp->names.emplace(clause.lib, Entry{bit(NameClass::LIBRARY), 0, ""});
            regionp->uses.push_back(Use{&package(clause.pkg), "all"});
        }
        if (!uses.empty() || !done.insert(names.back()).second) return;
        const auto it = m_contexts.find(names.back());
        if (it == m_contexts.end()) {
            regionp->opaque = true;
            return;
        }
        for (const ScopeEvent& event : it->second->events) {
            if (event.kind == ScopeEvent::DECLARE) {
                declare(regionp, event, 0);
            } else if (event.kind == ScopeEvent::USE) {
                use(regionp, event, false);
            } else if (event.kind == ScopeEvent::CONTEXT) {
                expandContext(regionp, event.names, done);
            }
        }
    }

    //! Check an attribute specification of a name
    void decorate(const Region* regionp, const ScopeEvent& event) {
        const auto it = regionp->names.find(event.names[0]);
        if (it == regionp->names.end() || !visible(*regionp, it->second)) {
            // A port named in the architecture is common, though it belongs to the entity
            if (!find(regionp, event.names[0])) unknown(regionp, event);
        } else if (!(it->second.classes
                     & (bit(event.cls) | bit(NameClass::ALIAS)
                        | bit(NameClass::OVERLOAD_ALIAS)))) {
            event.flp->v3error("VHDL: '" + event.spelling + "' is not of the class '"
                               + event.names[1] + "' (IEEE 1076-2008 7.2).");
        }
    }

    void check(const ScopeUnit& unit) {
        m_unitp = &unit;
        const std::vector<Region*>& regions = m_unitRegions[&unit];
        std::size_t opened = 0;
        Region* regionp = regions[opened];
        if (!unit.primary.empty()) {
            const auto& primaries
                = unit.kind == ScopeUnit::ARCHITECTURE ? m_entities : m_packageRegions;
            const auto it = primaries.find(unit.primary);
            if (it != primaries.end()) regionp->parentp = it->second;
        }
        for (m_at = 0; m_at < unit.events.size(); ++m_at) {
            const ScopeEvent& event = unit.events[m_at];
            switch (event.kind) {
            case ScopeEvent::OPEN: regionp = regions[++opened]; break;
            case ScopeEvent::CLOSE: regionp = regionp->parentp; break;
            case ScopeEvent::CONTEXT: {
                if (!m_contexts.count(event.names.back())
                    && ieeeContextUses(event.names).empty()) {
                    event.flp->v3error("VHDL: context '" + event.names.back()
                                       + "' was not analyzed (IEEE 1076-2008 13.4).");
                }
                std::set<std::string> done;
                expandContext(regionp, event.names, done);
                break;
            }
            case ScopeEvent::DECLARE: break;
            case ScopeEvent::DECORATE: decorate(regionp, event); break;
            case ScopeEvent::ENTITY:
            case ScopeEvent::REFER: refer(regionp, event); break;
            case ScopeEvent::USE: use(regionp, event, true); break;
            }
        }
    }

public:
    explicit NameCheck(const vhdlnative::DesignLibrary& library)
        : m_library{library} {
        for (const auto& entry : predefinedNames()) {
            m_units.emplace(entry.first, NameClass::PACKAGE);
        }
        for (const ScopeUnit& unit : library.scopes) collect(unit);
        // A secondary unit sees the use clauses of its primary unit
        for (const bool secondary : {false, true}) {
            for (const ScopeUnit& unit : library.scopes) {
                if (unit.primary.empty() != secondary) check(unit);
            }
        }
    }
};

}  // namespace

void V3VhdlNative::emit(AstNetlist* rootp, const std::vector<V3VhdlNativeFile>& files) {
    const int errorsBefore = V3Error::errorCount();
    std::set<const AstNodeModule*> otherModules;  // Of SystemVerilog sources
    for (AstNodeModule* modp = rootp->modulesp(); modp; modp = VN_AS(modp->nextp(), NodeModule)) {
        otherModules.insert(modp);
    }
    EmitContext ctx{rootp};
    for (const V3VhdlNativeFile& file : files) vhdlnative::parseFile(file, ctx.library);
    // A parse error may have dropped design units, so elaboration would report spurious
    // missing-architecture and unknown-entity errors on top of the real diagnostic
    if (V3Error::errorCount() != errorsBefore) return;
    RuleChecker{}.check(ctx.library);
    if (V3Error::errorCount() != errorsBefore) return;
    vhdlnative::bindDesign(ctx.library);
    if (V3Error::errorCount() != errorsBefore) return;
    expandContexts(ctx.library);

    ctx.topConfigp = findTopConfiguration(ctx.library);
    ctx.topName = ctx.topConfigp ? ctx.topConfigp->entityName
                                 : VString::downcase(v3Global.opt.topModule());
    ctx.archByEntity = resolveArchitectures(ctx.library, ctx.topConfigp);
    prepareModules(ctx);
    createSelectedArchModules(ctx);
    orderEntities(ctx);
    elaborateEntities(ctx);
    finishElaboration(ctx);
    std::vector<AstNodeModule*> vhdlModules;
    for (AstNodeModule* modp = rootp->modulesp(); modp; modp = VN_AS(modp->nextp(), NodeModule)) {
        if (!otherModules.count(modp)) vhdlModules.push_back(modp);
    }
    for (AstNodeModule* const modp : vhdlModules) {
        if (ctx.design.forcedExternals.empty()) break;
        // The name alone, as the path is not resolved here; it only prepares for a force
        for (AstNode* stmtp = modp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            AstVar* const varp = VN_CAST(stmtp, Var);
            if (varp && ctx.design.forcedExternals.count(varp->name())) varp->isContinuously(true);
        }
    }
    vhdlnative::packRealTargets(rootp, ctx.design);
    vhdlnative::checkDrivers(rootp, ctx.design);
    vhdlnative::checkDrivingValues(rootp, ctx.design);
    vhdlnative::removeSelfAssigns(rootp, vhdlModules);
    vhdlnative::auditTiming(rootp, ctx.design, ctx.topps);
    vhdlnative::lowerHighZVariables(rootp, ctx.design);
    vhdlnative::foldHighZCompares(rootp);
    vhdlnative::resolveHighZDrivers(rootp, ctx.design);
    vhdlnative::makeCombProcesses(rootp, ctx.design);
    vhdlnative::linkPackageSignalRefs(rootp, ctx.packages);
    vhdlnative::makeInoutsFourState(rootp);
    vhdlnative::normalizeBitSelects(rootp);
    for (AstModule* const modp : ctx.removedps) modp->deleteTree();
    // The top module is found by the name --top-module gives, here the configuration's
    if (ctx.topConfigp && ctx.modules[ctx.topName]) {
        ctx.modules[ctx.topName]->name(ctx.topConfigp->name);
    }
    // Elaboration reports the names of the code it reaches itself, with what they are used for
    if (V3Error::errorCount() == errorsBefore) NameCheck{ctx.library};
}
