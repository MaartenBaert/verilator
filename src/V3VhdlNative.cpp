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
#include "V3Parse.h"
#include "V3VhdlGenerics.h"
#include "V3VhdlLink.h"
#include "V3VhdlNativeAst.h"
#include "V3VhdlNativeBind.h"
#include "V3VhdlNativeLower.h"

#include <algorithm>
#include <cctype>
#include <deque>
#include <functional>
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

void warnSkippedPsl(const std::vector<FileLine*>& flps) {
    for (FileLine* const flp : flps) {
        flp->v3warn(SPECIFYIGN, "Ignoring unsupported: PSL in VHDL. It is not checked.");
    }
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

using Foreign = vhdlnative::Design::Foreign;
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
    std::set<std::string> verilogEntities;  // Entities that Verilog instantiates
    std::set<std::string> verilogBases;  // Those of which it needs the module with the defaults
    //! In place of an entity whose generics Verilog sets, see V3VhdlGenerics
    struct StandIn final {
        std::string entity;  // Folded name
        AstModule* modp;  // The module, once made
    };
    std::map<std::string, StandIn> standIns;  // By the name of the module
    bool variantsKnown = false;  // V3VhdlGenerics has the list
    // Entities in elaboration order, instantiated entities first
    std::vector<const vhdlnative::EntityUnit*> order;
    std::set<std::string> deletedModules;  // Entity names whose base module is removed
    //! Those modules. The tables of `design` have pointers to what is in them, so that has to
    //! stay until the last use of these tables, or a new node could take its address.
    std::vector<AstModule*> removedps;
    // Entities whose generics lack defaults, elaborated per instance
    std::vector<const vhdlnative::EntityUnit*> unelaborated;
    // Entities with unconstrained ports, elaborated per instance
    std::vector<const vhdlnative::EntityUnit*> portUnelaborated;
    std::map<std::string, AstNodeModule*> absentps;  // In place of the entities without a module

    void addAbsent(FileLine* flp, const std::string& name, const std::string& libname,
                   const std::string& why) {
        AstNodeModule*& modpr = absentps[name];
        if (!modpr) modpr = V3VhdlLink::newAbsent(flp, name, libname, why);
    }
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

//! The names of Verilog modules or ports, which VHDL finds without regard to case
class VerilogNames final {
    std::map<std::string, std::set<std::string>> m_names;  // By the name in lower case

public:
    void add(const std::string& name) { m_names[VString::downcase(name)].insert(name); }
    bool has(const std::string& name) const {
        const auto it = m_names.find(VString::downcase(name));
        return it != m_names.end() && it->second.count(name);
    }
    //! What a VHDL name may stand for. An extended identifier has to match exactly.
    std::set<std::string> find(const std::string& vhdlName) const {
        const bool extended = vhdlName[0] == '\\';
        const std::string name = extended ? AstNode::encodeName(literal(vhdlName)) : vhdlName;
        const auto it = m_names.find(VString::downcase(name));
        if (it == m_names.end()) return {};
        if (!extended) return it->second;
        return it->second.count(name) ? std::set<std::string>{name} : std::set<std::string>{};
    }
    //! The characters that an extended identifier stands for, or any other name itself
    static std::string literal(const std::string& vhdlName) {
        if (vhdlName[0] != '\\') return vhdlName;
        std::string result;
        for (std::size_t i = 1; i + 1 < vhdlName.size(); ++i) {
            result += vhdlName[i];
            if (vhdlName[i] == '\\') ++i;  // Doubled
        }
        return result;
    }
    //! Report a name that may stand for several
    static void ambiguous(FileLine* flp, const std::string& what,
                          const std::set<std::string>& names) {
        std::string list;
        for (const std::string& name : names) {
            list += (list.empty() ? "" : ", ") + AstNode::prettyNameQ(name);
        }
        flp->v3error("VHDL: " << what << " may be any of " << list
                              << " in Verilog, which differ only in case; write an extended"
                                 " identifier such as \\"
                              << AstNode::prettyName(*names.begin()) << "\\ to choose one.");
    }
};

//! The names of the files that may have the Verilog module of a component in the directories of
//! the libraries: the one that VHDL writes, and that in lower case
std::vector<std::string> libraryModules(FileLine* flp, const std::string& vhdlName) {
    const std::string name = VerilogNames::literal(vhdlName);
    std::vector<std::string> tries{name};
    if (VString::downcase(name) != name) tries.push_back(VString::downcase(name));
    std::vector<std::string> found;
    for (const std::string& tryName : tries) {
        const std::string path = v3Global.opt.filePath(flp, tryName, "", "");
        if (path.empty() || v3Global.opt.fileSourceLang(path) == V3SourceLang::VHDL) continue;
        found.push_back(tryName);
    }
    return found;
}

//! The declarations of a region, folded and as written
using VhdlNames = std::map<std::string, std::string>;

//! What VHDL has for a name in Verilog: something with that name in any case, or an extended
//! identifier with exactly that text. Folded and as written.
std::vector<VhdlNames::value_type> findInVhdl(const VhdlNames& declared,
                                              const std::string& verilogName) {
    const std::string name = AstNode::prettyName(verilogName);
    std::string extended = "\\";
    for (const char c : name) extended += c == '\\' ? "\\\\" : std::string{c};
    std::vector<VhdlNames::value_type> found;
    for (const std::string& folded : {VString::downcase(name), extended + '\\'}) {
        const auto it = declared.find(folded);
        if (it != declared.end()) found.push_back(*it);
    }
    return found;
}

//! The names of an instance that are not written as the other language declares them
class Spellings final {
    std::string m_list;  // Of these names

public:
    void add(const std::string& written, const std::string& declared) {
        if (written == declared) return;
        m_list += (m_list.empty() ? "'" : ", '") + written + "' for '" + declared + '\'';
    }
    //! The warning, or an empty text
    std::string message(const std::string& what, const std::string& where) const {
        if (m_list.empty()) return "";
        return what + " does not write all names as " + where + " does: " + m_list
               + ". Other tools may not find these.";
    }
};

//! The names that an instance in a Verilog module can connect: the variables of the module, and
//! those of the generate blocks around the instance
class VisibleNames final : public VNVisitorConst {
    VerilogNames m_names;  // The names found
    std::set<const AstNode*> m_aroundps;  // These generate blocks

    // VISITORS
    void visit(AstVar* nodep) override { m_names.add(nodep->name()); }
    void visit(AstGenBlock* nodep) override {
        if (m_aroundps.count(nodep)) iterateChildrenConst(nodep);
    }
    void visit(AstNodeFTask*) override {}
    void visit(AstNodeBlock*) override {}
    void visit(AstNodeModule*) override {}  // A class
    void visit(AstCell*) override {}
    void visit(AstNodeExpr*) override {}
    void visit(AstNode* nodep) override { iterateChildrenConst(nodep); }

public:
    // CONSTRUCTORS
    VisibleNames(AstNodeModule* modp, const AstCell* cellp) {
        const AstNode* nodep = cellp;
        while (const AstNode* const backp = nodep->backp()) {
            // Else the node before it in the same list
            if (backp->nextp() != nodep) m_aroundps.insert(backp);
            nodep = backp;
        }
        iterateChildrenConst(modp);
    }
    // METHODS
    const VerilogNames& names() const { return m_names; }
};

//! The Verilog modules. This reads the files of those that Verilog names from the directories of
//! the libraries, as V3LinkCells would do later, and so knows all that Verilog needs of VHDL. It
//! writes these names in the instances and binds as VHDL has them, which V3LinkCells and
//! V3LinkDot need. An instance or bind that may mean several things is an error once it is known
//! to be part of the design.
class VerilogModules final {
    // TYPES
    struct Entity final {
        std::string spelling;
        std::string module;  // Name of its module
        VhdlNames generics;
        VhdlNames ports;
        VhdlNames objects;  // All that a bind may connect in each architecture
        std::map<std::string, VhdlNames> archObjects;  // And in this one, by its folded name
        bool hasView = false;  // Has a port with a mode view
    };
    //! A name in Verilog of an entity
    struct Use final {
        const AstNodeModule* modp;  // Module that has it, or null
        FileLine* flp;
        std::string name;  // As written
        std::vector<VhdlNames::value_type> entities;  // What it may mean
    };

    // STATE
    EmitContext& m_ctx;  // The design
    VInFilter* const m_filterp;  // To read files with
    std::set<const AstNodeModule*>& m_otherModules;  // Those that are no VHDL
    std::deque<AstNodeModule*> m_pending;  // Those whose instances were not looked at yet
    std::set<std::string> m_known;  // Exact names of everything that Verilog may name
    VerilogNames m_names;  // Of the modules
    std::map<std::string, AstNodeModule*> m_modules;  // By exact name
    std::map<std::string, std::set<std::string>> m_libraries;  // That have each exact name
    std::set<std::string> m_tried;  // Names that were looked for in the libraries
    VhdlNames m_entityNames;
    std::map<std::string, Entity> m_entities;  // By folded name
    std::map<std::string, std::string> m_entityOf;  // Folded name, by the name of the module
    std::vector<Use> m_uses;
    std::map<const AstBind*, std::string> m_bindNames;  // As each bind to an entity writes it
    // The entities of the instances with a name, or "", in a module and (nullptr) in all of them
    std::map<std::pair<const AstNodeModule*, std::string>, std::set<std::string>> m_instances;
    std::set<std::string> m_defparamInstances;  // Names of those that a defparam is for

    // METHODS
    void add(AstNodeModule* modp) {
        m_otherModules.insert(modp);
        m_pending.push_back(modp);
        m_known.insert(modp->name());
        if (!VN_IS(modp, Module)) return;
        m_libraries[modp->name()].insert(modp->libname());
        // As in V3LinkCells, the first one of a name counts
        if (m_modules.emplace(modp->name(), modp).second) m_names.add(modp->name());
    }
    void addEntities() {
        const auto add = [](VhdlNames& names, const auto& decls) {
            for (const auto& decl : decls) names.insert(decl.names.begin(), decl.names.end());
        };
        for (const vhdlnative::UnparsedUnit& unit : m_ctx.library.unparsed) {
            if (!unit.isEntity) continue;
            const std::string& name = *unit.names.begin();
            m_entityNames.emplace(name, name);
            m_entities[name].spelling = VerilogNames::literal(name);
        }
        for (const vhdlnative::EntityUnit& unit : m_ctx.library.entities) {
            if (!m_entityNames.emplace(unit.name, unit.spelling).second) continue;
            Entity& entity = m_entities[unit.name];
            entity.spelling = VerilogNames::literal(unit.spelling);
            add(entity.generics, unit.generics);
            add(entity.ports, unit.ports);
            entity.objects = entity.ports;
            add(entity.objects, unit.generics);
            add(entity.objects, unit.decls);
            entity.hasView
                = std::any_of(unit.ports.begin(), unit.ports.end(),
                              [](const vhdlnative::PortDecl& port) { return port.isView; });
        }
        for (const vhdlnative::Architecture& unit : m_ctx.library.archs) {
            const auto it = m_entities.find(unit.entityName);
            if (it != m_entities.end()) add(it->second.archObjects[unit.name], unit.decls);
        }
    }
    void parse(FileLine* flp, const std::string& name, const std::string& libname) {
        AstNode* const lastp = m_ctx.m_rootp->modulesp()->lastp();
        V3Parse{m_ctx.m_rootp, m_filterp}.parseFile(flp, name, true, false, libname,
                                                    "Cannot find ");
        for (AstNode* nodep = lastp->nextp(); nodep; nodep = nodep->nextp()) {
            add(VN_AS(nodep, NodeModule));
        }
    }
    //! Read what V3LinkCells would read for a name in Verilog
    void readNamed(const AstNode* nodep, const std::string& name, const std::string& libname) {
        if (m_known.count(name)) return;
        const std::string text = AstNode::prettyName(name);
        const std::string path = v3Global.opt.filePath(nodep->fileline(), text, "", "");
        if (path.empty() || v3Global.opt.fileSourceLang(path) == V3SourceLang::VHDL) return;
        if (m_tried.insert(text).second) parse(nodep->fileline(), text, libname);
    }
    void readNamed(AstNodeModule* modp) {
        std::vector<std::pair<const AstNode*, std::string>> names;
        const auto addModule = [&](const AstNode* nodep, const std::string& name) {
            if (findInVhdl(m_entityNames, name).empty()) names.emplace_back(nodep, name);
        };
        modp->foreach([&](const AstNode* nodep) {
            if (const AstCell* const cellp = VN_CAST(nodep, Cell)) {
                addModule(nodep, cellp->modName());
            } else if (const AstIfaceRefDType* const refp = VN_CAST(nodep, IfaceRefDType)) {
                addModule(nodep, refp->ifaceName());
            } else if (const AstBind* const bindp = VN_CAST(nodep, Bind)) {
                if (VN_IS(bindp->targetp(), ParseRef)) addModule(nodep, bindp->targetp()->name());
            } else if (const AstPackageImport* const importp = VN_CAST(nodep, PackageImport)) {
                names.emplace_back(nodep, importp->pkgName());
            } else if (const AstPackageExport* const exportp = VN_CAST(nodep, PackageExport)) {
                names.emplace_back(nodep, exportp->pkgName());
            }
        });
        for (const auto& entry : names) readNamed(entry.first, entry.second, modp->libname());
    }
    //! Report a name in Verilog that several declarations in VHDL have, or the other way round
    void ambiguous(const AstNodeModule* modp, FileLine* flp, const std::string& what,
                   const std::vector<std::string>& candidates, const std::string& wayOut) const {
        std::string list;
        for (const std::string& candidate : candidates) {
            list += (list.empty()                     ? ""
                     : candidate == candidates.back() ? " or "
                                                      : ", ")
                    + candidate;
        }
        m_ctx.design.lengthErrors.push_back({modp, flp,
                                             "VHDL: " + what + " may be " + list
                                                 + ", which differ at most in case; " + wayOut
                                                 + '.'});
    }
    //! The one declaration in VHDL that a name stands for, or null
    const VhdlNames::value_type* only(const std::vector<VhdlNames::value_type>& found,
                                      const AstNodeModule* modp, const AstNode* nodep,
                                      const std::string& entity) const {
        if (found.empty()) return nullptr;
        if (found.size() > 1) {
            std::vector<std::string> candidates;
            for (const auto& entry : found) candidates.push_back(entry.second);
            ambiguous(modp, nodep->fileline(),
                      nodep->prettyNameQ() + " of VHDL entity '" + entity + "'", candidates,
                      "rename one of them");
        }
        return &found[0];
    }
    void warnSpellings(const AstNodeModule* modp, FileLine* flp, const std::string& what,
                       const Entity& entity, const Spellings& spellings) const {
        const std::string message
            = spellings.message(what, "VHDL entity '" + entity.spelling + "'");
        if (message.empty()) return;
        m_ctx.design.auditNotes.push_back({modp, V3ErrorCode::VHDLCASE, flp, message});
    }
    static AstPin* newStarPin(FileLine* flp, const std::string& port, const std::string& signal) {
        AstPin* const pinp
            = new AstPin{flp, 0, port, new AstParseRef{flp, signal, nullptr, nullptr}};
        pinp->svDotName(true);
        pinp->svImplicit(true);
        return pinp;
    }
    //! The pin of `.*`, or null. `connected` gets the names of the others.
    static const AstPin* findStar(const AstCell* cellp, std::set<std::string>& connected) {
        const AstPin* starp = nullptr;
        for (const AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            if (pinp->dotStar()) starp = pinp;
            connected.insert(pinp->name());
        }
        return starp;
    }
    //! Let the `.*` of an entity find the signals of the Verilog module in any case
    void expandStar(AstCell* cellp, AstNodeModule* modp, const Entity& entity,
                    Spellings& spellings) {
        std::set<std::string> connected;
        const AstPin* const starp = findStar(cellp, connected);
        if (!starp) return;
        const VisibleNames signals{modp, cellp};
        for (const auto& port : entity.ports) {
            if (connected.count(port.first)) continue;
            const std::set<std::string> found = signals.names().find(port.first);
            if (found.empty()) continue;  // V3LinkDot reports it
            if (found.size() > 1) {
                std::vector<std::string> candidates;
                for (const std::string& name : found) {
                    candidates.push_back(AstNode::prettyNameQ(name));
                }
                ambiguous(modp, starp->fileline(),
                          "the signal for port '" + port.second + "' of VHDL entity '"
                              + entity.spelling + "' in .*",
                          candidates, "connect it by name");
            }
            spellings.add(AstNode::prettyName(*found.begin()), VerilogNames::literal(port.second));
            cellp->addPinsp(newStarPin(starp->fileline(), port.first, *found.begin()));
        }
    }
    //! Write the names of an entity in an instance, if it is one of that. The instance is in
    //! `modp`, or null if it is a bind to an entity or to a path.
    void nameInstance(AstCell* cellp, AstNodeModule* modp) {
        const std::vector<VhdlNames::value_type> found
            = findInVhdl(m_entityNames, cellp->modName());
        for (const AstNodeModule* const inp :
             std::initializer_list<const AstNodeModule*>{modp, nullptr}) {
            m_instances[{inp, cellp->name()}].insert(found.empty() ? "" : found[0].first);
        }
        if (found.empty()) return;
        const std::string name = found[0].first;
        const Entity& entity = m_entities.at(name);
        const std::string written = AstNode::prettyName(cellp->modName());
        m_uses.push_back({modp, cellp->modNameFileline(), written, found});
        m_ctx.verilogEntities.insert(name);
        cellp->modName(entity.module);
        Spellings spellings;
        spellings.add(written, entity.spelling);
        for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            const auto ports = findInVhdl(entity.ports, pinp->name());
            if (const auto* const portp = only(ports, modp, pinp, entity.spelling)) {
                spellings.add(pinp->prettyName(), VerilogNames::literal(portp->second));
                pinp->name(portp->first);
            }
        }
        for (AstPin* pinp = cellp->paramsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            const auto generics = findInVhdl(entity.generics, pinp->name());
            if (const auto* const genericp = only(generics, modp, pinp, entity.spelling)) {
                spellings.add(pinp->prettyName(), VerilogNames::literal(genericp->second));
                pinp->name(genericp->first);
            }
        }
        if (modp) expandStar(cellp, modp, entity, spellings);
        const bool sets = cellp->paramsp() || m_defparamInstances.count(cellp->name());
        if (!sets || entity.generics.empty()) {
            m_ctx.verilogBases.insert(name);
        } else if (entity.hasView) {
            if (cellp->paramsp()) cellp->paramsp()->unlinkFrBackWithNext()->deleteTree();
            cellp->modName(entity.spelling + " #(...)");
            m_ctx.addAbsent(cellp->modNameFileline(), cellp->modName(), "work",
                            "Unsupported: VHDL entity '" + entity.spelling
                                + "' with generics that Verilog sets, as it has a port with a mode"
                                  " view.");
        } else {
            cellp->modName(entity.module + "__Vgenerics");
            m_ctx.standIns.emplace(cellp->modName(), EmitContext::StandIn{name, nullptr});
        }
        warnSpellings(modp, cellp->modNameFileline(), "Instance " + cellp->prettyNameQ(), entity,
                      spellings);
    }
    //! Write the name of a generic in a defparam. Which instance that is for is only known here if
    //! it is in the same module. Otherwise the name has to be right for all that it can be.
    void nameDefParam(const AstNodeModule* modp, const AstDefParam* defparamp) {
        AstParseRef* const targetp = VN_AS(defparamp->targetp(), ParseRef);
        const VhdlNames::value_type* genericp = nullptr;
        const std::string instance = instanceOf(defparamp);
        const auto it = VN_IS(defparamp->pathp(), Dot) ? m_instances.end()
                                                       : m_instances.find({modp, instance});
        for (const std::string& name :
             it == m_instances.end() ? m_instances[{nullptr, instance}] : it->second) {
            if (name.empty()) return;
            const Entity& entity = m_entities.at(name);
            const auto generics = findInVhdl(entity.generics, targetp->name());
            if (generics.empty()) continue;
            if (generics.size() != 1 || (genericp && genericp->first != generics[0].first)) return;
            genericp = &*entity.generics.find(generics[0].first);
        }
        if (!genericp) return;
        Spellings spellings;
        spellings.add(targetp->prettyName(), VerilogNames::literal(genericp->second));
        const std::string message = spellings.message("The defparam", "the VHDL entity");
        if (!message.empty()) {
            m_ctx.design.auditNotes.push_back(
                {modp, V3ErrorCode::VHDLCASE, targetp->fileline(), message});
        }
        targetp->name(genericp->first);
    }
    //! The name of the instance that a defparam is for, without those above it
    static std::string instanceOf(const AstDefParam* defparamp) {
        const AstNode* pathp = defparamp->pathp();
        while (const AstDot* const dotp = VN_CAST(pathp, Dot)) pathp = dotp->rhsp();
        return pathp->name();
    }
    //! Write the name of the module of an entity in a bind to it. Null, or the Verilog module that
    //! it is a bind to.
    AstNodeModule* nameBind(AstBind* bindp) {
        AstParseRef* const targetp = VN_CAST(bindp->targetp(), ParseRef);
        if (!targetp) return nullptr;
        const std::vector<VhdlNames::value_type> found
            = findInVhdl(m_entityNames, targetp->name());
        if (found.empty()) {
            const auto it = m_modules.find(targetp->name());
            return it == m_modules.end() ? nullptr : it->second;
        }
        const std::string written = targetp->prettyName();
        m_uses.push_back({nullptr, targetp->fileline(), written, found});
        m_bindNames.emplace(bindp, written);
        targetp->name(moduleOf(found[0].first));
        return nullptr;
    }

public:
    // CONSTRUCTORS
    VerilogModules(EmitContext& ctx, VInFilter* filterp,
                   std::set<const AstNodeModule*>& otherModules)
        : m_ctx{ctx}
        , m_filterp{filterp}
        , m_otherModules{otherModules} {
        for (AstNodeModule* const modp : ctx.m_rootp->modulespList()) add(modp);
        addEntities();
        nameEntities();
    }

    // METHODS
    const VerilogNames& names() const { return m_names; }
    const std::map<std::string, AstNodeModule*>& modules() const { return m_modules; }
    //! The name for the module of an entity
    const std::string& moduleOf(const std::string& entity) const {
        return m_entities.at(entity).module;
    }
    const std::set<std::string>& libraries(const std::string& name) const {
        return m_libraries.at(name);
    }
    //! Do that for all modules that were read since the last time
    void nameEntities() {
        std::vector<AstNodeModule*> modps;
        while (!m_pending.empty()) {
            modps.push_back(m_pending.front());
            m_pending.pop_front();
            readNamed(modps.back());
        }
        for (auto& entry : m_entities) {
            // The instances choose by the name, so no Verilog module may have the same. This is
            // done only once, as the modules are made after that.
            std::string& name = entry.second.module;
            if (!name.empty()) continue;
            name = vhdlnative::encodedName(entry.first);
            if (m_names.has(name) && entry.first != m_ctx.topName) name += "__Ventity";
            m_entityOf.emplace(name, entry.first);
        }
        std::vector<std::pair<const AstNodeModule*, const AstDefParam*>> defparamps;
        for (const AstNodeModule* const modp : modps) {
            modp->foreach([&](const AstDefParam* defparamp) {
                defparamps.emplace_back(modp, defparamp);
                m_defparamInstances.insert(instanceOf(defparamp));
            });
        }
        for (AstNodeModule* const modp : modps) {
            std::vector<AstBind*> bindps;
            modp->foreach([&](AstBind* bindp) { bindps.push_back(bindp); });
            std::map<const AstCell*, AstNodeModule*> boundps;  // And where each one goes
            for (AstBind* const bindp : bindps) {
                AstNodeModule* const targetp = nameBind(bindp);
                bindp->foreach([&](const AstCell* cellp) { boundps.emplace(cellp, targetp); });
            }
            std::vector<AstCell*> cellps;
            modp->foreach([&](AstCell* cellp) { cellps.push_back(cellp); });
            for (AstCell* const cellp : cellps) {
                const auto it = boundps.find(cellp);
                nameInstance(cellp, it == boundps.end() ? modp : it->second);
            }
        }
        for (const auto& entry : defparamps) nameDefParam(entry.first, entry.second);
    }
    //! Write the names of an entity where a bind connects them. These depend on the architecture,
    //! so there is a copy of the bind for each module of the entity. `originalp` is the one that
    //! was copied.
    void nameActuals(AstBind* bindp, const AstBind* originalp, const AstNodeModule* modp,
                     const std::string& entityName, const std::string& archName) const {
        const Entity& entity = m_entities.at(entityName);
        VhdlNames declared = entity.objects;
        const auto archIt = entity.archObjects.find(archName);
        if (archIt != entity.archObjects.end()) {
            declared.insert(archIt->second.begin(), archIt->second.end());
        }
        Spellings spellings;
        spellings.add(m_bindNames.at(originalp), entity.spelling);
        for (AstNode* nodep = bindp->cellsp(); nodep; nodep = nodep->nextp()) {
            AstCell* const cellp = VN_CAST(nodep, Cell);
            if (!cellp) continue;
            cellp->foreach([&](AstParseRef* refp) {
                const AstDot* const dotp = VN_CAST(refp->backp(), Dot);
                if (dotp && dotp->rhsp() == refp) return;
                const auto objects = findInVhdl(declared, refp->name());
                if (const auto* const objectp = only(objects, modp, refp, entity.spelling)) {
                    spellings.add(refp->prettyName(), VerilogNames::literal(objectp->second));
                    refp->name(objectp->first);
                }
            });
            std::set<std::string> connected;
            const AstPin* const starp = findStar(cellp, connected);
            const auto it = m_modules.find(cellp->modName());
            if (!starp || it == m_modules.end()) continue;
            for (AstNode* stmtp = it->second->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                const AstPort* const portp = VN_CAST(stmtp, Port);
                if (!portp || connected.count(portp->name())) continue;
                const auto objects = findInVhdl(declared, portp->name());
                if (const auto* const objectp = only(objects, modp, portp, entity.spelling)) {
                    spellings.add(portp->prettyName(), VerilogNames::literal(objectp->second));
                    cellp->addPinsp(newStarPin(starp->fileline(), portp->name(), objectp->first));
                }
            }
        }
        warnSpellings(modp, bindp->targetp()->fileline(), "The bind", entity, spellings);
    }
    //! The entity of a module, or null. This is not for the modules of other architectures and
    //! other values of the generics.
    const std::string* entityOf(const std::string& module) const {
        const auto it = m_entityOf.find(module);
        return it == m_entityOf.end() ? nullptr : &it->second;
    }
    //! Read the files of the Verilog module of a component. With two, the name may be ambiguous.
    void readForComponent(FileLine* flp, const std::string& name) {
        if (!m_names.find(name).empty()) return;
        for (const std::string& tryName : libraryModules(flp, name)) {
            if (!m_tried.insert(tryName).second) continue;
            if (!m_ctx.m_rootp->stdPackagep() && v3Global.opt.stdPackage()) {
                // Not read yet if all files on the command line are VHDL
                parse(flp, V3Options::getStdPackagePath(), "work");
            }
            parse(flp, tryName, "work");
        }
        nameEntities();
    }
    //! Report the names that may mean an entity or something else, now that all modules are known
    void checkUses() {
        const auto candidatesOf = [&](const std::vector<VhdlNames::value_type>& entities) {
            std::vector<std::string> candidates;
            std::set<std::string> modules;
            for (const auto& entity : entities) {
                candidates.push_back("VHDL entity '" + entity.second + "'");
                for (const std::string& name : m_names.find(entity.first)) modules.insert(name);
            }
            for (const std::string& name : modules) {
                candidates.push_back("Verilog module " + AstNode::prettyNameQ(name));
            }
            return candidates;
        };
        for (const Use& use : m_uses) {
            const std::vector<std::string> candidates = candidatesOf(use.entities);
            if (candidates.size() < 2) continue;
            ambiguous(use.modp, use.flp, "'" + use.name + "'", candidates, "rename one of them");
        }
        for (const vhdlnative::Design::ComponentUse& use : m_ctx.design.componentUses) {
            const std::vector<std::string> candidates
                = candidatesOf({*m_entityNames.find(use.entity)});
            if (candidates.size() < 2) continue;
            ambiguous(use.modp, use.flp, "component '" + use.entity + "'", candidates,
                      "write \"entity work." + use.entity
                          + "\" for the entity, or an extended identifier such as \\"
                          + AstNode::prettyName(*m_names.find(use.entity).begin())
                          + "\\ for the component of the module");
        }
    }
};

//! Remove the design units that the top does not need, so that these may have constructs that are
//! not supported. A unit needs those whose names are anywhere in its text, which may be too many.
//! A Verilog module that is only read later, for a component, may name others.
class UnneededUnits final {
    // STATE
    vhdlnative::DesignLibrary& m_library;  // The units
    std::multimap<std::string, const vhdlnative::DesignUnit*> m_units;  // By name
    std::set<std::string> m_needed;  // Names of units, maybe also of something else
    bool m_all = false;  // It is not known what is needed, so everything may be

    // METHODS
    void findNeeded(std::vector<std::string> pending) {
        while (!pending.empty()) {
            const std::string name = std::move(pending.back());
            pending.pop_back();
            if (!m_needed.insert(name).second) continue;
            const auto range = m_units.equal_range(name);
            for (auto it = range.first; it != range.second; ++it) {
                pending.insert(pending.end(), it->second->mentions.begin(),
                               it->second->mentions.end());
            }
        }
    }
    template <typename T_Unit>
    static void keep(std::vector<T_Unit>& units, const std::function<bool(const T_Unit&)>& test) {
        std::vector<T_Unit> kept;
        for (T_Unit& unit : units) {
            if (test(unit)) kept.push_back(std::move(unit));
        }
        units = std::move(kept);
    }

public:
    // CONSTRUCTORS
    UnneededUnits(EmitContext& ctx, const VerilogModules& verilog)
        : m_library{ctx.library} {
        using namespace vhdlnative;
        const DesignLibrary& library = m_library;
        for (const EntityUnit& unit : library.entities) m_units.emplace(unit.name, &unit);
        for (const Architecture& unit : library.archs) m_units.emplace(unit.entityName, &unit);
        for (const PackageUnit& unit : library.packages) m_units.emplace(unit.name, &unit);
        for (const ContextUnit& unit : library.contexts) m_units.emplace(unit.name, &unit);
        for (const PackageInstance& unit : library.packageInstances) {
            if (!unit.inner) m_units.emplace(unit.name, &unit);
        }
        for (const ConfigurationUnit& unit : library.configurations) {
            m_units.emplace(unit.name, &unit);
            m_units.emplace(unit.entityName, &unit);  // It applies to that also when not named
        }
        std::set<std::string> known;  // Entities
        for (const EntityUnit& unit : library.entities) known.insert(unit.name);
        const std::string top = VString::downcase(v3Global.opt.topModule());
        bool topKnown = m_units.count(top);
        for (const UnparsedUnit& unit : library.unparsed) {
            topKnown = topKnown || unit.names.count(top);
            if (unit.isEntity) known.insert(unit.names.begin(), unit.names.end());
        }
        m_all = !topKnown && verilog.names().find(top).empty();  // Reported later
        std::vector<std::string> roots{top};
        roots.insert(roots.end(), ctx.verilogEntities.begin(), ctx.verilogEntities.end());
        ctx.m_rootp->foreach([&](const AstConfigUse* usep) {
            roots.push_back(VString::downcase(usep->cellname()));
        });
        findNeeded(std::move(roots));
        const auto look = [&](const std::string& name) {
            const std::string folded = foldedName(name);
            if (!m_needed.count(folded) || known.count(folded)) return;
            m_all = m_all
                    || (verilog.names().find(name).empty()
                        && !libraryModules(ctx.m_rootp->fileline(), name).empty());
        };
        const auto lookForAll = [&](const auto& units) {
            for (const auto& unit : units) {
                for (const std::string& name : unit.componentNames) look(name);
            }
        };
        lookForAll(library.packages);
        lookForAll(library.entities);
        lookForAll(library.archs);
        for (const ConfigurationUnit& unit : library.configurations) {
            for (const ConfigBinding& binding : unit.bindings) look(binding.entity);
        }
    }
    ~UnneededUnits() = default;

    // METHODS
    //! Report what is unsupported in the units that are needed
    void report() const {
        for (const vhdlnative::UnparsedUnit& part : m_library.unparsed) {
            if (m_all
                || std::any_of(part.names.begin(), part.names.end(),
                               [&](const std::string& name) { return m_needed.count(name); })) {
                vhdlnative::unsupportedError(part.flp, part.what);
            }
        }
    }
    void remove() {
        using namespace vhdlnative;
        if (m_all) return;
        const auto needed = [&](const std::string& name) { return m_needed.count(name) != 0; };
        keep<EntityUnit>(m_library.entities, [&](const auto& unit) { return needed(unit.name); });
        keep<Architecture>(m_library.archs,
                           [&](const auto& unit) { return needed(unit.entityName); });
        keep<PackageUnit>(m_library.packages, [&](const auto& unit) { return needed(unit.name); });
        keep<ContextUnit>(m_library.contexts, [&](const auto& unit) { return needed(unit.name); });
        keep<ConfigurationUnit>(m_library.configurations, [&](const auto& unit) {
            return needed(unit.name) || needed(unit.entityName);
        });
        const auto around = [](const PackageInstance& inst) {
            return [&](const auto& unit) { return inst.place.begin.sameUnit(unit.place.begin); };
        };
        keep<PackageInstance>(m_library.packageInstances, [&](const PackageInstance& inst) {
            if (!inst.inner) return needed(inst.name);
            return std::any_of(m_library.entities.begin(), m_library.entities.end(), around(inst))
                   || std::any_of(m_library.archs.begin(), m_library.archs.end(), around(inst));
        });
    }
};

//! Give the generics of the top the values of -G. V3LinkDot does it for the parameters of a
//! Verilog top, and what is left after that is reported.
void takeParameters(EmitContext& ctx) {
    vhdlnative::DesignLibrary& library = ctx.library;
    const std::string& topName = ctx.topName;
    std::set<std::string> instances = ctx.verilogEntities;  // Of any unit
    for (const vhdlnative::Architecture& arch : library.archs) {
        collectInstances(arch.stmts, instances);
    }
    for (const vhdlnative::ConfigurationUnit& config : library.configurations) {
        for (const vhdlnative::ConfigBinding& binding : config.bindings) {
            instances.insert(binding.entity);
        }
    }
    for (vhdlnative::EntityUnit& entity : library.entities) {
        const bool instantiated = instances.count(entity.name);
        if (topName.empty() ? instantiated : entity.name != topName) continue;
        for (vhdlnative::GenericDecl& generic : entity.generics) {
            const vhdlnative::DeclaredName& name = generic.names[0];
            // The options only tell whether they have an exact name
            for (const std::string& option :
                 {name.second, name.first, VString::upcase(name.first)}) {
                if (!v3Global.opt.hasParameter(option)) continue;
                generic.given = v3Global.opt.parameter(option);
                FileLine* const flp = new FileLine{FileLine::commandLineFilename()};
                generic.givenFlp = flp;
                flp->newContent();
                flp->contentp()->pushText("-G" + option + '=' + generic.given + '\n');
                flp->contentLineno(1);
                const int column = static_cast<int>(option.size()) + 4;
                flp->column(column, column);
                if (generic.isType || generic.isSubprogram) {
                    vhdlnative::unsupportedError(flp, "-G for a generic that is not a constant");
                } else if (instantiated) {
                    // An instance without a value for it needs the default that is written
                    vhdlnative::unsupportedError(
                        flp, "-G for an entity that the design also instantiates");
                }
                break;
            }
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
        instp->entityChosen = true;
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
            instp->entityChosen = true;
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
void prepareModules(EmitContext& ctx, const VerilogModules& verilog) {
    ctx.design.declarations = ctx.library.declarations;
    ctx.design.metavalues = ctx.library.metavalues;
    ctx.design.standard.reset(new vhdlnative::StandardTypes{*ctx.design.declarations});
    ctx.design.externalConstants = ctx.library.externalConstants;
    ctx.design.readAttributes = ctx.library.readAttributes;
    ctx.design.timedUpdates = ctx.library.timedUpdates;
    vhdlnative::lowerPackages(ctx.library, ctx.m_rootp, ctx.packages, ctx.design);
    vhdlnative::createModules(ctx.library.entities, ctx.m_rootp, ctx.modules,
                              [&](const std::string& name) { return verilog.moduleOf(name); });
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
        const std::string moduleName = vhdlnative::encodedName(selection.first) + "__Varch"
                                       + std::to_string(++ctx.design.specSeq);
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

//! Leave the modules with the defaults of the generics to the instances that use these
void postponeEntity(EmitContext& ctx, const vhdlnative::EntityUnit& entity,
                    const vhdlnative::Architecture& arch) {
    ctx.design.postponed.emplace(ctx.modules[entity.name], &arch);
    for (const auto& entry : ctx.design.archModules) {
        if (entry.first.first != entity.name) continue;
        ctx.design.postponed.emplace(entry.second,
                                     ctx.design.archsByName[entity.name].at(entry.first.second));
    }
}

//! Lower the postponed modules that Verilog instantiates, and without --top-module those that no
//! instance names, as each can be a top. True if there were any.
bool lowerPostponed(EmitContext& ctx) {
    bool any = false;
    // Parents first: they tell what their children are
    for (auto it = ctx.order.rbegin(); it != ctx.order.rend(); ++it) {
        const vhdlnative::EntityUnit& entity = **it;
        AstModule* const modp = ctx.modules[entity.name];
        const auto postponedIt = ctx.design.postponed.find(modp);
        if (postponedIt == ctx.design.postponed.end()) continue;
        if (ctx.verilogBases.count(entity.name)) {
            ctx.design.baseUsed.insert(entity.name);
        } else if (ctx.design.instantiated.count(entity.name)
                   || !v3Global.opt.topModule().empty()
                   || ctx.verilogEntities.count(entity.name)) {
            continue;
        }
        any = true;
        const vhdlnative::Architecture& arch = *postponedIt->second;
        ctx.design.postponed.erase(postponedIt);
        vhdlnative::lower(ctx.m_rootp, entity, arch, modp, ctx.packages, ctx.modules, ctx.design);
    }
    return any;
}

//! Elaborate every entity in dependency order, recording the ones needing an instance
void elaborateEntities(EmitContext& ctx) {
    for (const vhdlnative::EntityUnit* const entryp : ctx.order) {
        const vhdlnative::EntityUnit& entity = *entryp;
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
        if (!entity.generics.empty() && entity.name != ctx.topName
            && (ctx.design.subEntities.count(entity.name)
                || ctx.verilogEntities.count(entity.name))
            && !vhdlnative::entityNeedsSpecialization(entity, ctx.design)) {
            postponeEntity(ctx, entity, *it->second);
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

//! The first generic without a default value, or an empty name
std::string firstUnbound(const vhdlnative::EntityUnit& entity) {
    for (const vhdlnative::GenericDecl& gen : entity.generics) {
        if (!gen.init && !gen.names.empty()) return gen.names.front().second;
    }
    return "";
}

//! A top entity takes no generic map, so a generic without a default cannot be bound
void reportUnboundTop(const vhdlnative::EntityUnit& entity) {
    const std::string generic = firstUnbound(entity);
    entity.flp->v3error(
        "VHDL: top entity '" + entity.spelling + "' "
        + (generic.empty() ? "has a generic whose default does not elaborate"
                           : "has generic '" + generic + "' without a default value")
        + ". Give it a value with -G, or a default, or instantiate it under a wrapper entity.");
}

//! Lower the entities with the generics that Verilog gives them. True if there were any.
bool lowerVariants(EmitContext& ctx, VInFilter* filterp) {
    if (ctx.standIns.empty() || ctx.variantsKnown) return false;
    ctx.variantsKnown = true;
    if (!V3VhdlGenerics::findVariants(filterp)) return false;
    std::map<std::string, const vhdlnative::EntityUnit*> entities;
    for (const auto& entry : ctx.design.entities) {
        entities.emplace(vhdlnative::encodedName(entry.first), entry.second);
    }
    bool any = false;
    for (auto& entry : V3VhdlGenerics::variants()) {
        V3VhdlGenerics::Variant& variant = entry.second;
        const auto it = entities.find(variant.entity);
        if (it == entities.end()) continue;  // The list is older than the design
        any = true;
        variant.modp = vhdlnative::lowerForVerilog(ctx.m_rootp, *it->second, variant, ctx.packages,
                                                   ctx.modules, ctx.design);
        if (!variant.modp) continue;
        variant.modp->inLibrary(true);  // It has no parent until V3Param, but is no top
        V3VhdlGenerics::addVariant(variant.modp);
    }
    return any;
}

//! Make the modules for the instances in Verilog that set generics
void makeStandIns(EmitContext& ctx) {
    for (auto& entry : ctx.standIns) {
        const vhdlnative::EntityUnit& entity = *ctx.design.entities.at(entry.second.entity);
        AstModule* const modp = new AstModule{entity.flp, entry.first, entity.libname};
        entry.second.modp = modp;
        modp->inLibrary(true);
        for (const vhdlnative::GenericDecl& generic : entity.generics) {
            for (const vhdlnative::DeclaredName& name : generic.names) {
                // Without a type, so that the value stays as it is
                modp->addStmtsp(
                    new AstVar{generic.flp, VVarType::GPARAM, name.first, VFlagChildDType{},
                               new AstBasicDType{generic.flp, VBasicDTypeKwd::LOGIC_IMPLICIT}});
            }
        }
        int pinNum = 0;
        for (const vhdlnative::PortDecl& port : entity.ports) {
            const VDirection direction
                = port.dir == vhdlnative::PortMode::INPUT    ? VDirection::INPUT
                  : port.dir == vhdlnative::PortMode::OUTPUT ? VDirection::OUTPUT
                                                             : VDirection::INOUT;
            for (const vhdlnative::DeclaredName& name : port.names) {
                AstVar* const varp
                    = new AstVar{port.flp, VVarType::PORT, name.first, modp->findLogicDType()};
                varp->direction(direction);
                varp->declDirection(direction);
                varp->declTyped(true);
                varp->pinNum(++pinNum);
                // V3LinkCells accepts an input without a connection if it has a default
                if (port.init && varp->isInput()) {
                    varp->valuep(new AstConst{port.flp, AstConst::BitFalse{}});
                }
                modp->addStmtsp(new AstPort{port.flp, pinNum, name.first});
                modp->addStmtsp(varp);
            }
        }
        // The signals that a hierarchical name in Verilog may be for
        const auto addSignals = [&](const std::vector<vhdlnative::Decl>& decls) {
            for (const vhdlnative::Decl& decl : decls) {
                if (decl.kind != vhdlnative::Decl::SIGNAL) continue;
                for (const vhdlnative::DeclaredName& name : decl.names) {
                    modp->addStmtsp(
                        new AstVar{decl.flp, VVarType::VAR, name.first, modp->findLogicDType()});
                }
            }
        };
        addSignals(entity.decls);
        const auto archIt = ctx.archByEntity.find(entity.name);
        if (archIt != ctx.archByEntity.end()) addSignals(archIt->second->decls);
        ctx.m_rootp->addModulesp(modp);
        V3VhdlGenerics::addStandIn(modp, vhdlnative::encodedName(entity.name));
    }
}

//! The message if Verilog uses an entity with its defaults and there is no module for that
std::string whyNotInVerilog(const vhdlnative::EntityUnit& entity,
                            const vhdlnative::Design& design) {
    const std::string generic = firstUnbound(entity);
    const auto portIt = design.unconstrainedPorts.find(&entity);
    return "Unsupported: VHDL entity '" + entity.spelling + "' in a Verilog module, as it has "
           + (generic.empty() && portIt != design.unconstrainedPorts.end()
                  ? "port '" + portIt->second->names.front().second + "' of an unconstrained type."
                  : "generic '" + generic + "' without a default value.");
}

//! What each module instantiates, also by the binds that name it, and through components
std::map<const AstNodeModule*, std::vector<vhdlnative::Design::Instance>>
findInstances(const EmitContext& ctx, const std::map<std::string, AstNodeModule*>& byName) {
    AstNetlist* const rootp = ctx.m_rootp;
    const std::map<std::string, Foreign>& foreigns = ctx.design.foreigns;
    std::map<const AstNodeModule*, std::vector<vhdlnative::Design::Instance>> resultps;
    const auto named = [&](const std::string& name) {
        const auto foreignIt = foreigns.find(name);
        if (foreignIt != foreigns.end()) return foreignIt->second.modp;
        const auto it = byName.find(name);
        return it == byName.end() ? nullptr : it->second;
    };
    // Which generics an instance in Verilog gives is not known yet, so it stands for all of them
    const auto add = [&](const AstNodeModule* parentp, AstCell* cellp, bool bound) {
        const auto it = ctx.standIns.find(cellp->modName());
        if (it == ctx.standIns.end()) {
            resultps[parentp].push_back({parentp, cellp, named(cellp->modName()), bound});
            return;
        }
        const std::string entity = vhdlnative::encodedName(it->second.entity);
        for (const auto& entry : V3VhdlGenerics::variants()) {
            if (entry.second.entity != entity) continue;
            resultps[parentp].push_back({parentp, cellp, entry.second.modp, bound});
        }
    };
    std::unordered_set<const AstCell*> boundps;
    rootp->foreach([&](const AstBind* bindp) {
        const AstParseRef* const targetp = VN_CAST(bindp->targetp(), ParseRef);
        const AstNodeModule* const parentp = targetp ? named(targetp->name()) : nullptr;
        for (AstNode* nodep = bindp->cellsp(); nodep; nodep = nodep->nextp()) {
            AstCell* const cellp = VN_CAST(nodep, Cell);
            if (!cellp) continue;
            boundps.insert(cellp);
            if (parentp) add(parentp, cellp, true);
        }
    });
    for (const auto& entry : byName) {
        const AstNodeModule* const parentp = entry.second;
        entry.second->foreach([&](AstCell* cellp) {
            if (boundps.count(cellp)) return;
            add(parentp, cellp, false);
        });
    }
    return resultps;
}

//! Find the instances of the design. Report the values of a wrong length, and what may simulate
//! unlike the synthesized logic, in the modules that are part of it.
void reportLiveNotes(EmitContext& ctx, const VerilogModules& verilog) {
    const std::string& topName = ctx.topName;
    std::map<std::string, AstNodeModule*> byName;
    for (AstNodeModule* modp = ctx.m_rootp->modulesp(); modp;
         modp = VN_AS(modp->nextp(), NodeModule)) {
        byName[modp->name()] = modp;
    }
    std::vector<AstNodeModule*> pending;
    if (v3Global.opt.topModule().empty()) {
        for (const auto& entry : ctx.modules) {
            if (entry.second && !ctx.deletedModules.count(entry.first)
                && !ctx.design.instantiated.count(entry.first)
                && !ctx.verilogEntities.count(entry.first)) {
                pending.push_back(entry.second);
            }
        }
        // V3LinkCells takes the Verilog modules that nothing instantiates as well
        std::set<std::string> instantiated;
        ctx.m_rootp->foreach([&](const AstCell* cellp) { instantiated.insert(cellp->modName()); });
        for (const auto& entry : ctx.design.foreigns) {
            if (entry.second.modp) instantiated.insert(entry.second.modp->name());
        }
        for (const auto& entry : verilog.modules()) {
            if (!entry.second->inLibrary() && !instantiated.count(entry.first)) {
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
    const auto instances = findInstances(ctx, byName);
    std::set<const AstNode*> live{nullptr};  // A package has no module
    while (!pending.empty()) {
        AstNodeModule* const modp = pending.back();
        pending.pop_back();
        if (!live.insert(modp).second) continue;
        const auto it = instances.find(modp);
        if (it == instances.end()) continue;
        for (const vhdlnative::Design::Instance& instance : it->second) {
            if (!instance.modp) continue;
            ctx.design.instances.push_back(instance);
            pending.push_back(instance.modp);
        }
    }
    for (const vhdlnative::Design::LengthError& error : ctx.design.lengthErrors) {
        if (!live.count(error.modp)) continue;
        if (error.unsupported) {
            error.flp->v3warn(E_UNSUPPORTED, error.message);
        } else {
            error.flp->v3error(error.message);
        }
    }
    for (const vhdlnative::Design::AuditNote& note : ctx.design.auditNotes) {
        if (!live.count(note.modp)) continue;
        note.flp->v3warnCode(note.code, note.message);
    }
}

//! Make a bind to an entity one to each module of that, as V3LinkCells only finds the base module
void bindToAll(EmitContext& ctx, const VerilogModules& verilog) {
    struct Target final {
        const AstNodeModule* modp;
        std::string arch;  // Folded name of its architecture
    };
    std::multimap<std::string, Target> targets;  // Besides the base, by the folded entity
    for (const auto& entry : ctx.design.specializations) {
        if (entry.second)
            targets.emplace(entry.first.entity, Target{entry.second, entry.first.arch});
    }
    for (const auto& entry : ctx.design.archModules) {
        if (!ctx.design.postponed.count(entry.second)) {
            targets.emplace(entry.first.first, Target{entry.second, entry.first.second});
        }
    }
    std::vector<AstBind*> bindps;
    ctx.m_rootp->foreach([&](AstBind* bindp) { bindps.push_back(bindp); });
    for (AstBind* const bindp : bindps) {
        const AstParseRef* const targetp = VN_CAST(bindp->targetp(), ParseRef);
        const std::string* const entityp = targetp ? verilog.entityOf(targetp->name()) : nullptr;
        if (!entityp) continue;
        const auto range = targets.equal_range(*entityp);
        for (auto it = range.first; it != range.second; ++it) {
            const Target& target = it->second;
            AstBind* const newp = bindp->cloneTree(false);
            VN_AS(newp->targetp(), ParseRef)->name(target.modp->name());
            verilog.nameActuals(newp, bindp, target.modp, *entityp, target.arch);
            bindp->addNextHere(newp);
        }
        const auto archIt = ctx.archByEntity.find(*entityp);
        if (archIt == ctx.archByEntity.end() || !ctx.modules[*entityp]) continue;
        verilog.nameActuals(bindp, bindp, ctx.modules[*entityp], *entityp, archIt->second->name);
    }
}

//! Report unelaborated entities and remove the base modules no instance binds to
void finishElaboration(EmitContext& ctx, const VerilogModules& verilog) {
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
    // Nor does anything use those that are still not lowered
    for (const auto& entry : ctx.modules) {
        if (ctx.design.postponed.count(entry.second)) ctx.deletedModules.insert(entry.first);
    }
    bindToAll(ctx, verilog);
    reportLiveNotes(ctx, verilog);
    for (const std::string& name : ctx.deletedModules) {
        if (AstModule* const modp = ctx.modules[name]) {
            const auto entityIt = ctx.design.entities.find(name);
            if (entityIt != ctx.design.entities.end()) {
                ctx.addAbsent(modp->fileline(), modp->name(), modp->libname(),
                              whyNotInVerilog(*entityIt->second, ctx.design));
            }
            ctx.modules[name] = nullptr;
            modp->unlinkFrBack();
            ctx.removedps.push_back(modp);
        }
    }
}

//######################################################################
// Rules on declarations and statements that depend on what the names denote, which the binder has
// found. They are checked on the syntax tree, as a body that is not called is not lowered.

//! A formal's class, with the default the mode gives it (IEEE 1076-2008 4.2.2.1)
vhdlnative::FormalDecl::Class formalClass(const vhdlnative::FormalDecl& formal) {
    using vhdlnative::FormalDecl;
    if (formal.cls != FormalDecl::CONSTANT) return formal.cls;
    return formal.mode == vhdlnative::PortMode::INPUT ? FormalDecl::CONSTANT
                                                      : FormalDecl::VARIABLE;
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

//! Checks what depends on the class of a name, in all units, as a subprogram that is never called
//! is not lowered. It uses the bindings, and runs also after an error of the binder: a name
//! without a declaration has no rule to break.
class RuleChecker final {
    using Expr = vhdlnative::Expr;
    using Stmt = vhdlnative::Stmt;
    using Concurrent = vhdlnative::Concurrent;
    using Declaration = vhdlnative::Declaration;
    using SubprogramDecl = vhdlnative::SubprogramDecl;
    using FormalDecl = vhdlnative::FormalDecl;
    using NameClass = vhdlnative::NameClass;
    using PortMode = vhdlnative::PortMode;

    // What an actual is, as far as the class of a formal asks
    enum class Actual : uint8_t { UNKNOWN, SIGNAL, VARIABLE, NEITHER };

    const SubprogramDecl* m_subp = nullptr;  // Innermost subprogram being checked
    bool m_pure = false;  // It is a pure function
    std::unordered_set<const Declaration*> m_own;  // The objects that it declares
    std::unordered_map<const Declaration*, PortMode> m_formals;  // All parameters
    std::unordered_set<const Declaration*> m_generics;  // Those that are constants
    bool m_inProcess = false;  // Within a process, however deeply
    const bool m_bound;  // All names have a declaration, so also the types of all parameters

    //! The name of an object that a name starts with, or null
    static const Expr* baseName(const Expr& expr) {
        const Expr* exprp = &expr;
        while (exprp->kind == Expr::INDEX || exprp->kind == Expr::SLICE
               || exprp->kind == Expr::SELECTED) {
            exprp = exprp->a.get();
        }
        return exprp->kind == Expr::NAME && exprp->declp && exprp->declp->isObject() ? exprp
                                                                                     : nullptr;
    }
    //! The object that a name denotes, for an alias the one that it renames or is a part of
    static const Declaration* objectOf(const Expr& name) {
        const Declaration* declp = name.declp;
        while (declp->partOfp) declp = declp->partOfp;
        return declp;
    }
    //! Whether an attribute is itself a signal
    static bool isSignalAttribute(const Expr& expr) {
        return expr.text == "delayed" || expr.text == "quiet" || expr.text == "stable"
               || expr.text == "transaction";
    }
    static bool isVariable(const NameClass cls) {
        return cls == NameClass::SIGNAL || cls == NameClass::VARIABLE;
    }
    //! The subprogram that a call calls, if the source declares it. That of an instance of a
    //! package is the one of the generic package.
    static const SubprogramDecl* calleeOf(const Expr& call) {
        if (call.role != Expr::ROLE_CALL || !call.declp) return nullptr;
        const Declaration* const declp = call.declp->targetp();
        return (declp->templatep ? declp->templatep : declp)->subprogramp;
    }
    bool isOutSignal(const Expr& name) const {
        const Declaration* const objectp = objectOf(name);
        const auto it = m_formals.find(objectp);
        return it != m_formals.end() && objectp->cls == NameClass::SIGNAL
               && it->second == PortMode::OUTPUT;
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
                const SubprogramDecl* const subp = calleeOf(*stmtp->value);
                if (subp && waits(*subp, seen)) return true;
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
    void checkPureReference(const Expr& name) const {
        const Declaration* const objectp = objectOf(name);
        if (!m_pure || !isVariable(objectp->cls) || m_own.count(objectp)) return;
        name.flp->v3error(std::string{"VHDL: a pure function references "}
                          + (objectp->cls == NameClass::SIGNAL ? "signal" : "variable") + " '"
                          + name.spelling
                          + "', which is declared outside it (IEEE 1076-2008 4.3).");
    }
    //! A name whose value is used
    void readName(const Expr& name) const {
        if (!name.declp || !name.declp->isObject()) return;
        checkPureReference(name);
        if (isOutSignal(name)) {
            name.flp->v3error("VHDL: signal parameter '" + name.spelling
                              + "' of mode out cannot be read (IEEE 1076-2008 6.5.2).");
        }
    }
    //! The indexes and slice bounds of a designator, whose object itself is not read
    void readIndexes(const Expr& expr) const {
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
    void signalAttribute(const Expr& expr) const {
        const Expr* const basep = baseName(*expr.a);
        if (basep && basep->declp->cls == NameClass::SIGNAL && m_formals.count(objectOf(*basep))) {
            expr.flp->v3error("VHDL: attribute '" + expr.text
                              + "' of a signal parameter (IEEE 1076-2008 6.5.2).");
        }
        const auto isDynamic = [&](const Expr& part) {
            return part.kind == Expr::NAME && part.declp && part.declp->isObject()
                   && (isVariable(part.declp->cls) || m_formals.count(objectOf(part)));
        };
        if (!expr.args.empty() && anyValue(*expr.args[0], isDynamic)) {
            expr.flp->v3error("VHDL: parameter of attribute '" + expr.text
                              + "' is not static (IEEE 1076-2008 16.2.4).");
        }
    }
    void read(const Expr& expr) const {
        switch (expr.kind) {
        case Expr::EXTERNAL: return;
        case Expr::NAME: readName(expr); return;
        case Expr::CALL: call(expr, false); return;
        case Expr::ATTR: {
            // Only these use the value of their prefix
            static const std::set<std::string> values{"active",        "delayed",    "driving",
                                                      "driving_value", "event",      "last_active",
                                                      "last_event",    "last_value", "quiet",
                                                      "stable",        "transaction"};
            if (isSignalAttribute(expr)) signalAttribute(expr);
            if (values.count(expr.text)) {
                // An `out` signal parameter has a driver to ask about (IEEE 1076-2008 6.5.2)
                const Expr* const basep = baseName(*expr.a);
                if ((expr.text == "driving" || expr.text == "driving_value") && basep
                    && isOutSignal(*basep)) {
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

    static Actual classOf(const Expr& expr) {
        switch (expr.kind) {
        case Expr::NAME:
        case Expr::INDEX:
        case Expr::SLICE:
        case Expr::SELECTED: break;
        case Expr::ATTR: return isSignalAttribute(expr) ? Actual::UNKNOWN : Actual::NEITHER;
        case Expr::CALL:
            // Of a variable it may be a conversion (IEEE 1076-2008 6.5.7.1)
            if (expr.args.size() == 1 && classOf(*expr.args[0]) != Actual::NEITHER) {
                return Actual::UNKNOWN;
            }
            return Actual::NEITHER;
        case Expr::CONVERSION:
            return classOf(*expr.a) == Actual::NEITHER ? Actual::NEITHER : Actual::UNKNOWN;
        case Expr::EXTERNAL:
        case Expr::UNAFFECTED: return Actual::UNKNOWN;
        default: return Actual::NEITHER;
        }
        if (expr.kind == Expr::NAME && expr.declp && expr.declp->cls == NameClass::LITERAL) {
            return Actual::NEITHER;
        }
        const Expr* const basep = baseName(expr);
        if (!basep) return Actual::UNKNOWN;
        switch (basep->declp->cls) {
        case NameClass::SIGNAL: return Actual::SIGNAL;
        case NameClass::VARIABLE: return Actual::VARIABLE;
        case NameClass::CONSTANT: return Actual::NEITHER;
        default: return Actual::UNKNOWN;
        }
    }
    //! Whether no index or slice bound of a name depends on a signal or a variable
    static bool staticName(const Expr& expr) {
        const auto isDynamic = [](const Expr& part) {
            return part.kind == Expr::NAME && part.declp && isVariable(part.declp->cls);
        };
        if (expr.kind == Expr::INDEX) {
            for (const auto& argp : expr.args) {
                if (anyValue(*argp, isDynamic)) return false;
            }
        } else if (expr.kind == Expr::SLICE) {
            if (anyValue(*expr.b, isDynamic) || anyValue(*expr.c, isDynamic)) return false;
        } else if (expr.kind != Expr::SELECTED) {
            return true;
        }
        return staticName(*expr.a);
    }

    static void checkActual(const Expr& actual, const Declaration::Formal& formal,
                            const std::string& name) {
        const Actual cls = classOf(actual);
        if (formal.cls == FormalDecl::SIGNAL) {
            if (cls == Actual::VARIABLE || cls == Actual::NEITHER) {
                actual.flp->v3error("VHDL: the actual of a signal parameter of '" + name
                                    + "' is not a signal (IEEE 1076-2008 4.2.2.1).");
            } else if (cls == Actual::SIGNAL && !staticName(actual)) {
                actual.flp->v3error("VHDL: the actual of a signal parameter of '" + name
                                    + "' is not a static name (IEEE 1076-2008 4.2.2.3).");
            }
        } else if (formal.cls == FormalDecl::VARIABLE && !formal.isFile
                   && (cls == Actual::SIGNAL || cls == Actual::NEITHER)) {
            actual.flp->v3error("VHDL: the actual of a variable parameter of '" + name
                                + "' is not a variable (IEEE 1076-2008 4.2.2.1).");
        }
    }
    void call(const Expr& expr, const bool procedure) const {
        const Declaration* const declp = expr.role == Expr::ROLE_CALL ? expr.declp : nullptr;
        if (const SubprogramDecl* const subp = calleeOf(expr)) {
            if (m_pure && subp->impure) {
                expr.flp->v3error("VHDL: a pure function calls impure function '" + declp->name
                                  + "' (IEEE 1076-2008 4.3).");
            }
            std::set<const SubprogramDecl*> seen;
            if (procedure && m_subp && m_subp->kind == SubprogramDecl::FUNCTION
                && waits(*subp, seen)) {
                expr.flp->v3error("VHDL: a function calls procedure '" + declp->name
                                  + "', which has a wait statement (IEEE 1076-2008 10.2).");
            }
        }
        for (std::size_t i = 0; i < expr.args.size(); ++i) {
            const Expr* const actualp = expr.args[i].get();
            if (!actualp) continue;
            const Declaration::Formal* const formalp
                = declp ? &declp->formals[expr.formalOf(i)] : nullptr;
            if (procedure && formalp) checkActual(*actualp, *formalp, declp->name);
            // An `out` signal parameter may be passed on to another `out` one
            const Expr* const basep = baseName(*actualp);
            if (basep && isOutSignal(*basep) && (!formalp || formalp->mode != PortMode::INPUT)) {
                readIndexes(*actualp);
            } else {
                read(*actualp);
            }
        }
    }

    //! An assignment target; `seen` collects the names of an aggregate one
    void target(const Expr& expr, const NameClass want, const bool force,
                std::set<const Declaration*>* seenp = nullptr) const {
        if (expr.kind == Expr::AGG_POSITIONAL || expr.kind == Expr::AGG_NAMED) {
            std::set<const Declaration*> seen;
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
        const Expr* const basep = baseName(expr);
        if (!basep) return;
        const bool signal = want == NameClass::SIGNAL;
        const std::string clause = signal ? "10.5.2.1" : "10.6.2.1";
        if (seenp && expr.kind == Expr::NAME && !seenp->insert(expr.declp).second) {
            expr.flp->v3error("VHDL: '" + expr.spelling
                              + "' is assigned twice in one aggregate target (IEEE 1076-2008 "
                              + clause + ").");
        }
        checkPureReference(*basep);
        const NameClass cls = basep->declp->cls;
        const auto formalIt = m_formals.find(objectOf(*basep));
        const bool formal = formalIt != m_formals.end();
        if (cls == NameClass::FILE) return;
        if (formal && formalIt->second == PortMode::INPUT && !force
            && (cls == want || cls == NameClass::CONSTANT)) {
            basep->flp->v3error(std::string{"VHDL: cannot assign to "}
                                + (expr.kind == Expr::NAME ? "" : "an element of ") + "'"
                                + basep->spelling + "', an in parameter (IEEE 1076-2008 " + clause
                                + ").");
        } else if (cls == NameClass::CONSTANT) {
            basep->flp->v3error("VHDL: cannot assign to constant '" + basep->spelling
                                + "' (IEEE 1076-2008 " + clause + ").");
        } else if (cls != want) {
            basep->flp->v3error("VHDL: target '" + basep->spelling + "' of a "
                                + (signal ? "signal" : "variable") + " assignment is not a "
                                + (signal ? "signal" : "variable") + " (IEEE 1076-2008 " + clause
                                + ").");
        } else if (signal && !formal && !force && !m_inProcess && m_subp
                   && m_subp->kind == SubprogramDecl::PROCEDURE) {
            basep->flp->v3error(
                "VHDL: procedure '" + m_subp->spelling + "' outside a process assigns '"
                + basep->spelling
                + "', which is not its formal parameter (IEEE 1076-2008 10.5.2.2).");
        }
    }

    //! A generic as a choice, alone or in an operation, is not locally static
    void checkStaticChoice(const Expr& expr) const {
        if (expr.kind == Expr::NAME) {
            if (m_generics.count(expr.declp)) {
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
                    choice.flp->v3error(std::string{"VHDL: duplicate choice in a "}
                                        + stmt.caseName() + " (IEEE 1076-2008 10.9).");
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
        case Stmt::ASSIGN: target(*stmt.target, NameClass::SIGNAL, force); break;
        case Stmt::VAR_ASSIGN: target(*stmt.target, NameClass::VARIABLE, force); break;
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
        statements(stmt.body);
    }

    //! Check that a subprogram declaration has a body, which repeats it
    static void checkBody(const SubprogramDecl& subp) {
        if (subp.hasBody) return;
        const SubprogramDecl& body = *subp.declp->subprogramp;
        if (!body.hasBody) {
            subp.flp->v3error("VHDL: a declaration of subprogram '" + subp.spelling
                              + "' has no body (IEEE 1076-2008 4.3).");
        } else if (!conforms(subp, body)) {
            body.flp->v3error("VHDL: the body of subprogram '" + body.spelling
                              + "' does not conform to its declaration (IEEE 1076-2008 4.10).");
        }
    }
    void generics(const std::vector<vhdlnative::GenericDecl>& decls) {
        for (const vhdlnative::GenericDecl& decl : decls) {
            for (const vhdlnative::DeclaredName& name : decl.names) m_generics.insert(name.declp);
        }
    }
    //! The declarations of a region and their bodies. Those of an entity may be in its
    //! architecture, and those of a package are in its body.
    template <typename T_Part>
    void declarations(const T_Part& part, const bool complete = true) {
        for (const vhdlnative::Decl& decl : part.decls) {
            if (decl.init) read(*decl.init);
        }
        for (const SubprogramDecl& subp : part.subprograms) {
            if (complete && m_bound) checkBody(subp);
            subprogram(subp);
        }
    }
    void subprogram(const SubprogramDecl& subp) {
        VL_RESTORER(m_subp);
        VL_RESTORER(m_pure);
        VL_RESTORER_CLEAR(m_own);
        const bool function = subp.kind == SubprogramDecl::FUNCTION;
        m_subp = &subp;
        // A procedure nested in a pure function counts only once it is called, so let it be
        m_pure = function && !subp.impure;
        for (const FormalDecl& formal : subp.formals) {
            // An impure function of VHDL-2019 may have any mode
            if (m_pure && (formal.mode != PortMode::INPUT || formal.cls == FormalDecl::VARIABLE)) {
                formal.flp->v3error("VHDL: a parameter of pure function '" + subp.spelling
                                    + "' must be a constant, signal or file of mode in "
                                      "(IEEE 1076-2008 4.2.2.1).");
            }
            for (const vhdlnative::DeclaredName& name : formal.names) {
                m_formals.emplace(name.declp, formal.mode);
                m_own.insert(name.declp);
            }
        }
        for (const vhdlnative::Decl& decl : subp.decls) {
            for (const vhdlnative::DeclaredName& name : decl.names) m_own.insert(name.declp);
        }
        declarations(subp);
        statements(subp.body);
    }

    void concurrents(const std::vector<std::unique_ptr<Concurrent>>& stmts) {
        for (const std::unique_ptr<Concurrent>& stmtp : stmts) {
            if (stmtp) concurrent(*stmtp);
        }
    }
    void concurrent(const Concurrent& stmt) {
        switch (stmt.kind) {
        case Concurrent::PROCESS: {
            VL_RESTORER(m_inProcess);
            m_inProcess = true;
            declarations(*stmt.process);
            statements(stmt.process->body);
            return;
        }
        case Concurrent::CALL: call(*stmt.value, true); return;
        case Concurrent::ASSIGN:
        case Concurrent::COND_ASSIGN: target(*stmt.target, NameClass::SIGNAL, false); return;
        case Concurrent::GEN_FOR:
        case Concurrent::BLOCK:
            generics(stmt.generics);
            declarations(stmt);
            concurrents(stmt.body);
            return;
        case Concurrent::GEN_IF:
            for (const vhdlnative::GenBranch& branch : stmt.branches) {
                declarations(branch);
                concurrents(branch.stmts);
            }
            return;
        default: return;
        }
    }

public:
    explicit RuleChecker(const bool bound)
        : m_bound{bound} {}
    void check(const vhdlnative::DesignLibrary& library) {
        std::set<std::string> withBody;
        for (const vhdlnative::PackageUnit& pkg : library.packages) {
            generics(pkg.generics);
            if (pkg.isBody) withBody.insert(pkg.name);
        }
        for (const vhdlnative::EntityUnit& entity : library.entities) generics(entity.generics);
        for (const vhdlnative::PackageUnit& pkg : library.packages) {
            declarations(pkg, withBody.count(pkg.name));
        }
        for (const vhdlnative::EntityUnit& entity : library.entities) {
            declarations(entity, false);
            concurrents(entity.stmts);
        }
        for (const vhdlnative::Architecture& arch : library.archs) {
            declarations(arch);
            concurrents(arch.stmts);
        }
    }
};

//! Find the Verilog module of each component without an entity, and its ports
class ForeignModules final {
    // TYPES
    struct Module final {
        VerilogNames names;  // Of its ports
        VerilogNames params;  // Of its parameters
        std::vector<const AstPort*> portps;  // Those ports
        std::map<std::string, const AstVar*> varps;  // Declaration of the direction of each
    };

    // STATE
    EmitContext& m_ctx;  // The design
    VerilogModules& m_verilog;  // Those modules
    std::map<const AstNodeModule*, Module> m_ports;  // Of each module that is used
    std::set<std::string> m_done;  // Names of the stand-ins that were looked at

    // METHODS
    const Module& portsOf(const AstNodeModule* modp) {
        const auto pair = m_ports.emplace(modp, Module{});
        Module& module = pair.first->second;
        if (!pair.second) return module;
        for (const AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            if (const AstPort* const portp = VN_CAST(nodep, Port)) {
                module.portps.push_back(portp);
                module.names.add(portp->name());
            } else if (const AstVar* const varp = VN_CAST(nodep, Var)) {
                if (varp->isGParam()) module.params.add(varp->name());
                if (varp->direction().isAny()) module.varps.emplace(varp->name(), varp);
            }
        }
        return module;
    }
    static std::string location(const AstNode* nodep, const std::string& what) {
        return '\n' + nodep->warnOther() + "... Location of " + what + '\n'
               + nodep->warnContextSecondary();
    }
    //! Find what a generic or port of the component is in the Verilog module
    static void matchName(Foreign& foreign, FileLine* flp, const std::string& kind,
                          const vhdlnative::DeclaredName& name, const VerilogNames& names,
                          Spellings& spellings) {
        const std::string component = "component '" + foreign.componentp->spelling + "'";
        const std::set<std::string> found = names.find(name.first);
        if (found.size() > 1) {
            VerilogNames::ambiguous(flp, kind + " '" + name.second + "' of " + component, found);
        } else if (found.empty()) {
            flp->v3error("VHDL: " << component << " declares " << kind << " '" << name.second
                                  << "', which Verilog module " << foreign.modp->prettyNameQ()
                                  << " does not have"
                                  << (kind == "generic" ? " as a parameter" : "") << ".\n"
                                  << flp->warnContextPrimary()
                                  << location(foreign.modp, "the module"));
        } else {
            foreign.names.emplace(name.first, *found.begin());
            spellings.add(VerilogNames::literal(name.second), AstNode::prettyName(*found.begin()));
        }
    }
    void matchNames(Foreign& foreign) {
        const vhdlnative::ComponentDecl& component = *foreign.componentp;
        const Module& module = portsOf(foreign.modp);
        const std::string verilog = "Verilog module " + foreign.modp->prettyNameQ();
        Spellings spellings;
        if (foreign.name == component.spelling) {  // Else a configuration names the module
            spellings.add(VerilogNames::literal(foreign.name), foreign.modp->prettyName());
        }
        for (const vhdlnative::GenericDecl& gen : component.generics) {
            for (const vhdlnative::DeclaredName& name : gen.names) {
                matchName(foreign, gen.flp, "generic", name, module.params, spellings);
            }
        }
        std::set<std::string> used;
        for (const vhdlnative::PortDecl& port : component.ports) {
            for (const vhdlnative::DeclaredName& name : port.names) {
                matchName(foreign, port.flp, "port", name, module.names, spellings);
                const std::set<std::string> found = module.names.find(name.first);
                used.insert(found.begin(), found.end());
            }
        }
        const std::string message
            = spellings.message("VHDL component '" + component.spelling + "'", verilog);
        if (!message.empty()) component.flp->v3warn(VHDLCASE, message);
        for (const AstPort* const portp : module.portps) {
            if (used.count(portp->name())) continue;
            const auto it = module.varps.find(portp->name());
            // V3LinkCells warns about an output
            if (it != module.varps.end()
                && (it->second->direction().isOutput()
                    || (it->second->direction().isInput() && it->second->valuep()))) {
                continue;
            }
            component.flp->v3error(
                "VHDL: " << verilog << " has port " << portp->prettyNameQ()
                         << ", which component '" << component.spelling << "' does not declare.\n"
                         << component.flp->warnContextPrimary() << location(portp, "the port"));
        }
    }

public:
    // CONSTRUCTORS
    ForeignModules(EmitContext& ctx, VerilogModules& verilog)
        : m_ctx{ctx}
        , m_verilog{verilog} {}

    // METHODS
    //! Do that for all components that were instantiated since the last time
    void find() {
        for (auto& entry : m_ctx.design.foreigns) {
            if (!m_done.insert(entry.first).second) continue;
            Foreign& foreign = entry.second;
            const int errors = V3Error::errorCount();
            m_verilog.readForComponent(foreign.flp, foreign.name);
            const std::set<std::string> found = m_verilog.names().find(foreign.name);
            if (found.size() > 1) {
                VerilogNames::ambiguous(foreign.flp, "'" + foreign.name + "'", found);
            } else if (!found.empty() && m_verilog.libraries(*found.begin()).size() > 1) {
                // V3LinkCells chooses by the library of each instance
                std::string list;
                for (const std::string& libname : m_verilog.libraries(*found.begin())) {
                    list += (list.empty() ? "" : ", ") + AstNode::prettyNameQ(libname);
                }
                vhdlnative::unsupportedError(
                    foreign.flp,
                    "component '" + foreign.name
                        + "' for a Verilog module that is in several libraries: " + list);
            } else if (!found.empty()) {
                foreign.modp = m_verilog.modules().at(*found.begin());
                matchNames(foreign);
            } else if (V3Error::errorCount() == errors) {
                foreign.flp->v3error("Cannot find VHDL entity or Verilog module '"
                                     << foreign.name << "' for instance '" << foreign.label
                                     << "'\n"
                                     << foreign.flp->warnMore()
                                     << "... Name the file that has it, or for Verilog its"
                                        " directory with -y");
            }
        }
    }
};

//! Write the extended identifiers as Verilator does, which has no other characters in its names
//! than those of C++. Until here they are as in VHDL.
void encodeNames(AstNetlist* rootp) {
    std::vector<AstPort*> portps;
    rootp->foreach([&](AstNode* nodep) {
        AstVar* const varp = VN_CAST(nodep, Var);
        AstCell* const cellp = VN_CAST(nodep, Cell);
        AstPort* const portp = VN_CAST(nodep, Port);
        if (!varp && !cellp && !portp && !VN_IS(nodep, Pin) && !VN_IS(nodep, ParseRef)
            && !VN_IS(nodep, NodeFTask) && !VN_IS(nodep, NodeFTaskRef) && !VN_IS(nodep, NodeBlock)
            && !VN_IS(nodep, GenBlock)) {
            return;
        }
        if (nodep->name().find('\\') == std::string::npos) return;
        if (portp) {
            portps.push_back(portp);
            return;
        }
        nodep->name(vhdlnative::encodedName(nodep->name()));
        if (varp) varp->origName(vhdlnative::encodedName(varp->origName()));
        if (cellp) cellp->origName(vhdlnative::encodedName(cellp->origName()));
    });
    for (AstPort* const portp : portps) {  // Its name cannot change
        portp->replaceWith(new AstPort{portp->fileline(), portp->pinNum(),
                                       vhdlnative::encodedName(portp->name())});
        portp->deleteTree();
    }
}

//! Make the instances those of the Verilog modules, now that all is lowered. V3LinkDot then links
//! the pins by name.
void linkForeignModules(EmitContext& ctx) {
    if (ctx.design.foreigns.empty()) return;
    ctx.m_rootp->foreach([&](AstCell* cellp) {
        const auto it = ctx.design.foreigns.find(cellp->modName());
        if (it == ctx.design.foreigns.end() || !it->second.modp) return;
        const Foreign& foreign = it->second;
        cellp->modName(foreign.modp->name());
        const std::string component = " of component '" + foreign.componentp->spelling + "'";
        int params = 0;
        std::vector<V3VhdlLink::ComponentGeneric> generics;
        for (const vhdlnative::GenericDecl& gen : foreign.componentp->generics) {
            for (const vhdlnative::DeclaredName& name : gen.names) {
                const auto nameIt = foreign.names.find(name.first);
                if (nameIt == foreign.names.end()) continue;  // Reported
                const Foreign::Generic& generic = foreign.generics.at(name.first);
                AstConst* const valuep = generic.valuep->cloneTree(false);
                using ComponentGeneric = V3VhdlLink::ComponentGeneric;
                const V3Number& num = valuep->num();
                generics.push_back({gen.flp, "generic '" + name.second + "'" + component,
                                    nameIt->second,
                                    num.isDouble()       ? ComponentGeneric::REAL
                                    : num.isFromString() ? ComponentGeneric::STRING
                                    : num.sized()        ? ComponentGeneric::VECTOR
                                                         : ComponentGeneric::NUMBER,
                                    num.width(), generic.hasNul});
                AstPin* const paramp
                    = new AstPin{cellp->fileline(), ++params, nameIt->second, valuep};
                paramp->param(true);
                cellp->addParamsp(paramp);
            }
        }
        V3VhdlLink::bindGenerics(cellp, generics);
        for (AstPin* pinp = cellp->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            const AstVar* const portp = pinp->modVarp();
            V3VhdlLink::bindPin(pinp, portp->fileline(),
                                "port " + portp->prettyNameQ() + component, portp->direction(),
                                portp->width());
            pinp->modVarp(nullptr);
            const auto portIt = foreign.names.find(portp->name());
            if (portIt != foreign.names.end()) pinp->name(portIt->second);  // Else reported
        }
    });
    for (const auto& entry : ctx.design.foreigns) {
        ctx.removedps.push_back(entry.second.standInp);
        entry.second.standInp->unlinkFrBack();
    }
}

}  // namespace

std::set<AstNodeModule*> V3VhdlNative::emit(AstNetlist* rootp,
                                            const std::vector<V3VhdlNativeFile>& files,
                                            VInFilter* filterp) {
    const int errorsBefore = V3Error::errorCount();
    std::set<const AstNodeModule*> otherModules;  // Of SystemVerilog sources
    for (AstNodeModule* modp = rootp->modulesp(); modp; modp = VN_AS(modp->nextp(), NodeModule)) {
        otherModules.insert(modp);
    }
    EmitContext ctx{rootp};
    for (const V3VhdlNativeFile& file : files) vhdlnative::parseFile(file, ctx.library);
    const vhdlnative::ConfigurationUnit* const configp = findTopConfiguration(ctx.library);
    ctx.topName = configp ? configp->entityName : VString::downcase(v3Global.opt.topModule());
    VerilogModules verilog{ctx, filterp, otherModules};
    UnneededUnits unneeded{ctx, verilog};
    unneeded.report();
    // A parse error may have dropped design units, so elaboration would report spurious
    // missing-architecture and unknown-entity errors on top of the real diagnostic
    if (V3Error::errorCount() != errorsBefore) return {};
    unneeded.remove();
    for (const auto& unit : ctx.library.entities) vhdlnative::warnSkippedPsl(unit.skippedPsl);
    for (const auto& unit : ctx.library.archs) vhdlnative::warnSkippedPsl(unit.skippedPsl);
    for (const auto& unit : ctx.library.packages) vhdlnative::warnSkippedPsl(unit.skippedPsl);
    ctx.topConfigp = findTopConfiguration(ctx.library);  // Again, as the units have moved
    takeParameters(ctx);
    resolveUsedConfigurations(ctx.library);
    vhdlnative::bindDesign(ctx.library);
    RuleChecker{V3Error::errorCount() == errorsBefore}.check(ctx.library);
    if (V3Error::errorCount() != errorsBefore) return {};

    ctx.archByEntity = resolveArchitectures(ctx.library, ctx.topConfigp);
    prepareModules(ctx, verilog);
    createSelectedArchModules(ctx);
    orderEntities(ctx);
    elaborateEntities(ctx);
    // A Verilog module that is read for a component may need more entities
    ForeignModules foreignModules{ctx, verilog};
    bool more = true;
    while (more) {
        foreignModules.find();
        if (V3Error::errorCount() != errorsBefore) break;
        const bool variants = lowerVariants(ctx, filterp);
        more = lowerPostponed(ctx) || variants;
    }
    verilog.checkUses();
    finishElaboration(ctx, verilog);
    std::vector<AstNodeModule*>& vhdlModules = ctx.design.moduleps;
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
    vhdlnative::auditTiming(ctx.design, ctx.topps);
    vhdlnative::lowerHighZVariables(rootp, ctx.design);
    vhdlnative::findResolvedSignals(rootp, ctx.design);
    vhdlnative::dropDefaults(rootp, ctx.design, ctx.topps);
    vhdlnative::resolveHighZDrivers(rootp, ctx.design);
    vhdlnative::makeCombProcesses(rootp, ctx.design, ctx.topps);
    vhdlnative::linkPackageSignalRefs(rootp, ctx.design);
    vhdlnative::makeInoutsFourState(rootp);
    vhdlnative::normalizeBitSelects(rootp);
    linkForeignModules(ctx);
    makeStandIns(ctx);
    encodeNames(rootp);
    for (AstModule* const modp : ctx.removedps) modp->deleteTree();
    for (const auto& entry : ctx.absentps) rootp->addModulesp(entry.second);
    // The top module is found by the name --top-module gives, here the configuration's
    if (ctx.topConfigp && ctx.modules[ctx.topName]) {
        ctx.modules[ctx.topName]->name(ctx.topConfigp->name);
    }
    std::set<AstNodeModule*> resultps{vhdlModules.begin(), vhdlModules.end()};
    for (const auto& entry : ctx.design.foreigns) resultps.erase(entry.second.standInp);
    return resultps;
}
