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
// Lowers one analyzed entity/architecture pair into the committed pre-width
// Verilator AST: the node shapes, dtype canonicalization and re-entry contract
// match what V3VhdlLink expects. VHDL identifiers are case-insensitive, so a name
// is emitted under its folded (lowercase) form -- the spelling as written stays
// available for diagnostics only.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlNativeLower.h"

#include "V3Error.h"
#include "V3FileLine.h"
#include "V3VhdlNativeLowerImpl.h"
#include "V3VhdlNativeTypes.h"
#include "V3VhdlShape.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vhdlnative {

//! The enumeration literals of the first 32 characters
static const char* const controlCharacterNames[]
    = {"nul", "soh", "stx", "etx", "eot", "enq", "ack", "bel", "bs",  "ht",  "lf",
       "vt",  "ff",  "cr",  "so",  "si",  "dle", "dc1", "dc2", "dc3", "dc4", "nak",
       "syn", "etb", "can", "em",  "sub", "esc", "fsp", "gsp", "rsp", "usp"};

int controlCharacterCode(const std::string& name) {
    for (int code = 0; code < 32; ++code) {
        if (name == controlCharacterNames[code]) return code;
    }
    return name == "del" ? 127 : -1;
}

std::string characterImage(int code) {
    if (code < 32) return controlCharacterNames[code];
    if (code == 127) return "del";
    if (code >= 128 && code < 160) return "c" + std::to_string(code);
    return std::string{"'"} + static_cast<char>(code) + "'";
}

std::string unitSuffix(const VType& type) {
    if (!type.isPhysical()) return "";
    return " " + (type.literals.empty() ? std::string{"fs"} : type.literals[0]);
}

//! Elaborated contents of one package, publishable to the units that use it
//! An alias: the designator it renames, and the type its mark declares

PackageTable::PackageTable()
    : m_implp{new Impl} {}
PackageTable::~PackageTable() = default;

//! The order in which the packages of a library elaborate: one that names another comes after
//! it, and after its body, which may have the value of a constant or the function that gives
//! one (IEEE 1076-2008 14.4). The order of the files does not matter then.
class PackageOrder final {
    //! A specification, a body or an instance
    struct Unit final {
        const PackageUnit* pkgp = nullptr;  // Specification or body, or
        const PackageInstance* instp = nullptr;  // Instance of a generic package
        std::set<std::string> names;  // Folded names of the packages it needs
        enum : uint8_t { WAITING, STARTED, DONE } state = WAITING;
    };
    std::map<std::string, Unit*> m_specps;  // Specification or instance of a name
    std::map<std::string, Unit*> m_bodyps;  // Body of a name
    std::deque<Unit> m_units;  // In source order
    std::vector<const Unit*> m_order;  // In the order of elaboration

    //! The units that have to be there before this one: the specifications it names
    std::vector<Unit*> neededps(const Unit& unit) const {
        std::vector<Unit*> resultps;
        const auto add = [&](const std::string& name) {
            const auto it = m_specps.find(name);
            if (it != m_specps.end() && it->second != &unit) resultps.push_back(it->second);
        };
        if (unit.pkgp && unit.pkgp->isBody) add(unit.pkgp->name);
        for (const std::string& name : unit.names) add(name);
        return resultps;
    }
    //! Whether the unit needs one that is not complete yet
    bool blocked(const Unit& unit, std::set<const Unit*>& seen) const {
        if (unit.state == Unit::STARTED) return true;
        if (unit.state == Unit::DONE || !seen.insert(&unit).second) return false;
        for (const Unit* const neededp : neededps(unit)) {
            if (blocked(*neededp, seen)) return true;
        }
        return false;
    }
    void visit(Unit& unit) {
        if (unit.state != Unit::WAITING) return;
        unit.state = Unit::STARTED;
        for (Unit* const neededp : neededps(unit)) {
            visit(*neededp);
            const PackageUnit* const pkgp = neededp->pkgp;
            const auto bodyIt = pkgp ? m_bodyps.find(pkgp->name) : m_bodyps.end();
            if (bodyIt == m_bodyps.end()) continue;
            // Two packages may use each other in their bodies
            std::set<const Unit*> seen;
            if (!blocked(*bodyIt->second, seen)) visit(*bodyIt->second);
        }
        unit.state = Unit::DONE;
        m_order.push_back(&unit);
    }

public:
    explicit PackageOrder(const DesignLibrary& library) {
        const auto add = [&](std::map<std::string, Unit*>& unitps, const auto& unit) {
            m_units.emplace_back();
            Unit* const newp = &m_units.back();
            unitps.emplace(unit.name, newp);
            newp->names = unit.neededPackages;
            return newp;
        };
        for (const PackageUnit& pkg : library.packages) {
            add(pkg.isBody ? m_bodyps : m_specps, pkg)->pkgp = &pkg;
        }
        for (const PackageInstance& inst : library.packageInstances) {
            if (inst.inner) continue;  // Elaborated with the unit that declares it
            add(m_specps, inst)->instp = &inst;
        }
        for (Unit& unit : m_units) visit(unit);
    }
    const std::vector<const Unit*>& order() const { return m_order; }
};

void lowerPackages(const DesignLibrary& library, AstNetlist* rootp, PackageTable& table,
                   Design& design) {
    // A package may refer to those elaborated before it, so it sees the table under construction
    Lowering lowering{rootp, &table.impl(), nullptr, &design};
    design.packageUnitsp = &library.packages;
    // A package that declares generics is a template: elaborate only its instances. The
    // generics are written in the specification alone.
    std::set<std::string> templates;
    for (const PackageUnit& pkg : library.packages) {
        if (!pkg.generics.empty()) templates.insert(pkg.name);
    }
    const PackageOrder order{library};
    for (const auto* const unitp : order.order()) {
        if (unitp->instp) {
            lowering.instantiatePackage(*unitp->instp, table.impl());
        } else if (!templates.count(unitp->pkgp->name)) {
            lowering.emitPackage(*unitp->pkgp, *unitp->pkgp->regionp, table.impl());
        }
    }
}

void linkPackageSignalRefs(AstNetlist* rootp, const Design& design) {
    // A reference to a package signal names its package, which the scope pass needs to find
    // the variable's scope; the references of one unit cannot name it themselves
    if (design.packageSignals.empty()) return;
    for (AstNodeModule* const modp : rootp->modulespList()) {
        modp->foreach([&](AstVarRef* const refp) {
            const auto it = design.packageSignals.find(refp->varp());
            if (it != design.packageSignals.end()) refp->classOrPackagep(it->second);
        });
    }
}

void normalizeBitSelects(AstNetlist* rootp) {
    AstNodeDType* const bitDtp
        = rootp->typeTablep()->findBasicDType(rootp->fileline(), VBasicDTypeKwd::BIT);
    rootp->foreach([bitDtp](AstSel* const selp) {
        if (selp->widthConst() != 1) return;
        const AstBasicDType* const dtp = VN_CAST(selp->dtypep(), BasicDType);
        if (!dtp || dtp->isSigned() || !dtp->keyword().isSameish(VBasicDTypeKwd::LOGIC)) return;
        selp->dtypep(bitDtp);
    });
}

//! The parts of a type. A field without bits counts as nothing.
static std::unique_ptr<V3VhdlShape> shapeOf(const VType& type) {
    std::unique_ptr<V3VhdlShape> shapep{new V3VhdlShape};
    shapep->width = type.width;
    if (type.kind == VType::RECORD) {
        for (const VField& field : type.fields.data()) {
            if (field.width > 0) shapep->fields.emplace_back(field.name, shapeOf(*field.type));
        }
    } else if (type.kind == VType::ARRAY && type.elemWidth > 1) {
        shapep->elemp = shapeOf(*type.elemp);
        shapep->left = type.width / type.elemWidth - 1;
        if (type.hasStaticBounds() && type.staticLow() >= 0) {
            shapep->left = static_cast<int>(type.staticLeft());
            shapep->right = static_cast<int>(type.staticRight());
        }
    }
    return shapep;
}

void markShapes(AstNetlist* rootp, const Design& design) {
    if (!v3Global.opt.fDecomposeVhdl()) return;
    std::unordered_map<const AstNodeDType*, const V3VhdlShape*> shapeps;
    rootp->foreach([&](AstVar* varp) {
        const auto it = design.shapes.find(varp->dtypep());
        if (it == design.shapes.end()) return;
        const V3VhdlShape*& shapepr = shapeps[varp->dtypep()];
        if (!shapepr) shapepr = V3VhdlShape::keep(shapeOf(*it->second));
        varp->vhdlShapep(shapepr);
    });
}

void NodeDeleter::operator()(AstNode* nodep) const { nodep->deleteTree(); }

std::string encodedName(const std::string& name) {
    std::string out;
    bool extended = false;  // In an extended identifier: before it may be a prefix of ours
    for (const char c : name) {
        if (c == '\\') extended = !extended;
        if (extended && c == '_' && !out.empty() && out.back() == '_') {
            out += "__05F";  // As AstNode::encodeName, so that it cannot be a name like __DOT__
        } else {
            out += std::isalnum(static_cast<unsigned char>(c)) || c == '_'
                       ? std::string{c}
                       : AstNode::encodeName({c});
        }
    }
    return out;
}

void createModules(const std::vector<EntityUnit>& entities, AstNetlist* rootp, ModuleMap& modules,
                   const std::function<std::string(const std::string&)>& nameOf) {
    for (const EntityUnit& entity : entities) {
        if (modules.count(entity.name)) continue;
        AstModule* const modp = new AstModule{entity.flp, nameOf(entity.name), entity.libname};
        modp->inLibrary(entity.inLibrary);
        rootp->addModulesp(modp);
        modules[entity.name] = modp;
    }
}

//! Whether a record element's type is an unconstrained array (its width is set elsewhere)
void collectUnconstrainedPorts(const DesignLibrary& library, AstNetlist* rootp,
                               const PackageTable& table, Design& design) {
    const Lowering lowering{rootp, &table.impl(), nullptr, &design};
    for (const EntityUnit& entity : library.entities) {
        for (const PortDecl& port : entity.ports) {
            if (port.isView || !lowering.leavesRangeOpen(port.type)) continue;
            design.unconstrainedPorts.emplace(&entity, &port);
            break;
        }
    }
}

bool entityNeedsSpecialization(const EntityUnit& entity, const Design& design) {
    if (design.unconstrainedPorts.count(&entity)) return true;
    for (const GenericDecl& gen : entity.generics) {
        // A type or subprogram generic has no default, and a value generic without one
        // cannot elaborate the base module
        if (gen.isType || gen.isSubprogram || !gen.init) return true;
    }
    return false;
}

bool lower(AstNetlist* rootp, const EntityUnit& entity, const Architecture& arch, AstModule* modp,
           const PackageTable& table, const ModuleMap& modules, Design& design,
           const PortBoundsMap* portBoundsp) {
    Lowering lowering{rootp, &table.impl(), &modules, &design};
    return lowering.emit(entity, arch, modp, nullptr, portBoundsp);
}

AstModule* lowerForVerilog(AstNetlist* rootp, const EntityUnit& entity,
                           const V3VhdlGenerics::Variant& variant, const PackageTable& table,
                           const ModuleMap& modules, Design& design) {
    Concurrent conc{Concurrent::INSTANCE};
    conc.flp = variant.flp;
    conc.instanceName = entity.name;
    std::map<std::string, DeclaredName> names;  // By those in the AST
    for (const GenericDecl& generic : entity.generics) {
        for (const DeclaredName& name : generic.names) {
            names.emplace(encodedName(name.first), name);
        }
    }
    for (const auto& value : variant.values) {
        const auto it = names.find(value.first);
        if (it == names.end()) {  // The list is older than the entity
            variant.flp->v3error("VHDL: entity '" + entity.spelling + "' has no generic '"
                                 + AstNode::prettyName(value.first) + "'.");
            return nullptr;
        }
        PortAssoc assoc;
        assoc.flp = value.second.flp;
        assoc.formal = it->second.first;
        assoc.formalSpelling = it->second.second;
        assoc.verilog = value.second.text;
        conc.genericAssociations.push_back(std::move(assoc));
    }
    return Lowering{rootp, &table.impl(), &modules, &design}.lowerForVerilog(conc, entity);
}

}  // namespace vhdlnative
