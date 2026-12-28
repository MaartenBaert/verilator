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

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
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

//! Whether two base type names are the same VHDL type or closely related (IEEE
//! 1076-2008 9.3.6): std_logic is the resolved subtype of std_ulogic, and
//! std_logic_vector of std_ulogic_vector (IEEE 1164)
bool baseTypesRelated(const std::string& a, const std::string& b) {
    if (a == b) return true;
    const auto logic
        = [](const std::string& name) { return name == "std_logic" || name == "std_ulogic"; };
    const auto logicVector = [](const std::string& name) {
        return name == "std_logic_vector" || name == "std_ulogic_vector";
    };
    return (logic(a) && logic(b)) || (logicVector(a) && logicVector(b));
}

//! The base type an array operator sees. The resolved VHDL-2008 numeric types are
//! subtypes of the numeric_std ones, so `u_unsigned` and `unsigned` are one base type.
bool arrayBaseTypesRelated(const std::string& a, const std::string& b) {
    const auto canonical = [](std::string name) {
        if (name == "u_unsigned") return std::string{"unsigned"};
        if (name == "u_signed") return std::string{"signed"};
        return name;
    };
    return baseTypesRelated(canonical(a), canonical(b));
}

std::string unitSuffix(const VType& type) {
    if (!type.isPhysical()) return "";
    return " " + (type.literals.empty() ? std::string{"fs"} : type.literals[0]);
}

//! Whether an integer expression is built only from literals and static scalar attributes,
//! so evaluating it cannot depend on a folded constant this pass has not completed
bool literalIntegerExpr(const Expr& expr) {
    switch (expr.kind) {
    case Expr::INT_LIT: return true;
    case Expr::PAREN:
    case Expr::UNARY: return expr.a && literalIntegerExpr(*expr.a);
    case Expr::BINARY:
        return expr.a && expr.b && literalIntegerExpr(*expr.a) && literalIntegerExpr(*expr.b);
    case Expr::ATTR:
        return expr.a && expr.a->kind == Expr::NAME
               && (expr.text == "high" || expr.text == "low" || expr.text == "left"
                   || expr.text == "right" || expr.text == "length");
    default: return false;
    }
}

//! Whether a case or selected-assignment selector is discrete, or a one-dimensional
//! array of a character type (IEEE 1076-2008 10.9)
bool discreteSelectorType(const VType& type) {
    if (type.kind == VType::LOGIC || type.kind == VType::BIT || type.kind == VType::BOOLEAN
        || (type.kind == VType::INT && !type.isPhysical()) || type.kind == VType::ENUM) {
        return true;
    }
    if (type.kind == VType::VECTOR) return true;
    if (type.kind == VType::ARRAY && type.elemp) {
        return type.elemp->kind == VType::LOGIC || type.elemp->kind == VType::BIT
               || type.elemp->kind == VType::BOOLEAN || type.elemp->kind == VType::ENUM
               || type.elemp->typeName == "character";
    }
    return false;
}

//! Whether a character literal may adopt `target`'s type (IEEE 1076-2008 9.3.2, 15.6)
bool charLiteralFits(const VType& target, char ch) {
    if (target.kind == VType::INT || target.kind == VType::REAL || target.kind == VType::FILE
        || target.kind == VType::LINE) {
        return false;
    }
    if (target.kind == VType::LOGIC) return target.typeName != "boolean";
    if (target.kind == VType::BIT) return true;
    if (target.kind == VType::ENUM) return target.declares(std::string{"'"} + ch + "'");
    // A character is modelled as its eight-bit code
    return target.isVector() && target.width == 8 && target.typeName == "character";
}

//! Elaborated contents of one package, publishable to the units that use it
//! An alias: the designator it renames, and the type its mark declares

PackageTable::PackageTable()
    : m_implp{new Impl} {}
PackageTable::~PackageTable() = default;

//! The multiple of the step unit that a predefined unit of `time' stands for, or false for
//! any other name. A physical type's own unit of the same name shadows the predefined one.
bool predefinedUnit(const std::string& unit, int64_t& out) {
    // The step unit of `time' is the femtosecond, so 2 sec is 2e15 and needs 64 bits
    static const std::pair<const char*, int64_t> timeUnits[] = {{"fs", 1},
                                                                {"fsec", 1},
                                                                {"ps", 1000},
                                                                {"psec", 1000},
                                                                {"ns", 1000000},
                                                                {"nsec", 1000000},
                                                                {"us", 1000000000},
                                                                {"usec", 1000000000},
                                                                {"ms", 1000000000000},
                                                                {"msec", 1000000000000},
                                                                {"sec", 1000000000000000},
                                                                {"min", 60000000000000000},
                                                                {"hr", 3600000000000000000}};
    for (const std::pair<const char*, int64_t>& timeUnit : timeUnits) {
        if (unit == timeUnit.first) {
            out = timeUnit.second;
            return true;
        }
    }
    return false;
}

//! Value of a physical literal: the abstract literal scaled to its type's step unit. The
//! literal names its unit but not its type, so the name is looked up in the table every
//! physical type's declaration adds to, which spans the design.
bool physicalValue(const Design& design, const Expr& expr, int64_t& out) {
    if (design.ambiguousUnits.count(expr.text)) {
        unsupportedError(expr.flp, "physical unit '" + expr.spelling + "' of two types");
        return false;
    }
    int64_t factor = 1;  // An abstract literal written without a unit names the step unit
    if (!expr.text.empty()) {
        const auto it = design.unitFactors.find(expr.text);
        if (it != design.unitFactors.end()) {
            factor = it->second;
        } else if (!predefinedUnit(expr.text, factor)) {
            expr.flp->v3error("Unknown VHDL physical unit: '" + expr.spelling + "'.");
            return false;
        }
    }
    // An integer literal stays exact, which a double does not beyond 2**53
    const int64_t count = expr.intValue;
    if (count > 0 && expr.realValue == static_cast<double>(count)
        && count <= std::numeric_limits<int64_t>::max() / factor) {
        out = count * factor;
        return true;
    }
    out = std::llround(expr.realValue * static_cast<double>(factor));
    return true;
}

//! Record one physical type's unit names and their multiples of the step unit. The first
//! declaration sets the step; each later one names an earlier unit of any physical type, or
//! a predefined one.
void addPhysicalUnits(const TypeDecl& decl, Design& design) {
    int64_t factor = 1;
    for (const TypeDecl::Unit& unit : decl.units) {
        if (unit.value && !physicalValue(design, *unit.value, factor)) return;
        const auto seen = design.unitFactors.find(unit.name);
        // Two physical types that are not each other's scope may give one name a different
        // multiple; only the expected type tells a literal which one it means
        if (seen != design.unitFactors.end() && seen->second != factor) {
            design.ambiguousUnits.insert(unit.name);
        }
        design.unitFactors[unit.name] = factor;
    }
}

//! Whether the expression converts to a real somewhere: such a conversion has no form
//! in the model, so the expression it belongs to must fold at elaboration time
bool mentionsRealValue(const Expr& expr) {
    if (expr.kind == Expr::REAL_LIT) return true;
    if (expr.kind == Expr::INDEX && expr.a && expr.a->kind == Expr::NAME
        && (expr.a->text == "real" || isMathRealFunction(expr.a->text))) {
        return true;
    }
    if (expr.a && mentionsRealValue(*expr.a)) return true;
    if (expr.b && mentionsRealValue(*expr.b)) return true;
    for (const ExprP& argp : expr.args) {
        if (argp && mentionsRealValue(*argp)) return true;
    }
    return false;
}

//! The order in which the packages of a library elaborate: one that names another comes after
//! it, and after its body, which may have the value of a constant or the function that gives
//! one (IEEE 1076-2008 14.4). The order of the files does not matter then.
class PackageOrder final {
    //! A specification, a body or an instance
    struct Unit final {
        const PackageUnit* pkgp = nullptr;  // Specification or body, or
        const PackageInstance* instp = nullptr;  // Instance of a generic package
        std::set<std::string> names;  // Folded names it mentions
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
    //! Reports a second unit of a name, which does not elaborate
    explicit PackageOrder(const DesignLibrary& library) {
        std::map<std::pair<ScopeUnit::Kind, std::string>, const ScopeUnit*> scopeps;
        for (const ScopeUnit& unit : library.scopes) {
            scopeps.emplace(std::make_pair(unit.kind, unit.name), &unit);
        }
        const auto add = [&](std::map<std::string, Unit*>& unitps, const auto& unit,
                             ScopeUnit::Kind kind, const char* what) -> Unit* {
            m_units.emplace_back();
            Unit* const newp = &m_units.back();
            if (!unitps.emplace(unit.name, newp).second) {
                m_units.pop_back();
                unit.flp->v3error("Duplicate VHDL " + std::string{what} + ": '" + unit.spelling
                                  + "'.");
                return nullptr;
            }
            for (const UseClause& use : unit.uses) newp->names.insert(use.pkg);
            const auto it = scopeps.find({kind, unit.name});
            if (it == scopeps.end()) return newp;  // An instance within another unit
            for (const ScopeEvent& event : it->second->events) {
                if (event.kind != ScopeEvent::REFER && event.kind != ScopeEvent::USE) continue;
                newp->names.insert(event.names.begin(), event.names.end());
            }
            return newp;
        };
        for (const PackageUnit& pkg : library.packages) {
            Unit* const unitp = pkg.isBody
                                    ? add(m_bodyps, pkg, ScopeUnit::PACKAGE_BODY, "package body")
                                    : add(m_specps, pkg, ScopeUnit::PACKAGE, "package");
            if (unitp) unitp->pkgp = &pkg;
        }
        for (const PackageInstance& inst : library.packageInstances) {
            Unit* const unitp = add(m_specps, inst, ScopeUnit::PACKAGE_INSTANCE, "package");
            if (!unitp) continue;
            unitp->instp = &inst;
            unitp->names.insert(inst.baseName);
        }
        for (Unit& unit : m_units) visit(unit);
        // A body completes a specification; without one it has no declarative region to extend
        for (const auto& entry : m_bodyps) {
            if (m_specps.count(entry.first)) continue;
            const PackageUnit& pkg = *entry.second->pkgp;
            pkg.flp->v3error("VHDL: package body '" + pkg.spelling
                             + "' has no package specification.");
        }
    }
    const std::vector<const Unit*>& order() const { return m_order; }
};

void lowerPackages(const DesignLibrary& library, AstNetlist* rootp, PackageTable& table,
                   Design& design) {
    // The table under construction is also what a package may import: a package's `use`
    // clause names the packages elaborated before it, as for an entity or architecture
    Lowering lowering{rootp, &table.impl(), nullptr, &design};
    // A package that declares generics is a template: elaborate only its instances. The
    // generics are written in the specification alone.
    std::set<std::string> templates;
    for (const PackageUnit& pkg : library.packages) {
        if (!pkg.generics.empty()) templates.insert(pkg.name);
    }
    // Libraries are not a namespace here, so two units of one name would silently
    // replace each other in the table; the order reports the second, as for a duplicate entity
    const PackageOrder order{library};
    for (const auto* const unitp : order.order()) {
        if (unitp->instp) {
            lowering.instantiatePackage(library.packages, *unitp->instp, table.impl());
        } else if (!templates.count(unitp->pkgp->name)) {
            lowering.emitPackage(*unitp->pkgp, table.impl());
        }
    }
}

void linkPackageSignalRefs(AstNetlist* rootp, const PackageTable& table) {
    // A reference to a package signal names its package, which the scope pass needs to find
    // the variable's scope; the references of one unit cannot name it themselves
    std::unordered_map<const AstVar*, AstPackage*> owners;
    for (const auto& entry : table.impl().packages) {
        for (const auto& signal : entry.second.signals) {
            owners[signal.second.varp] = signal.second.pkgp;
        }
    }
    if (owners.empty()) return;
    for (AstNodeModule* const modp : rootp->modulespList()) {
        modp->foreach([&](AstVarRef* const refp) {
            const auto it = owners.find(refp->varp());
            if (it != owners.end()) refp->classOrPackagep(it->second);
        });
    }
}

void normalizeBitSelects(AstNetlist* rootp) {
    AstNodeDType* const bitDtp
        = rootp->typeTablep()->findBasicDType(rootp->fileline(), VBasicDTypeKwd::BIT);
    rootp->foreach([bitDtp](AstSel* const selp) {
        if (selp->widthConst() != 1) return;
        const AstBasicDType* const dtp = VN_CAST(selp->dtypep(), BasicDType);
        if (!dtp || dtp->rangep() || !dtp->keyword().isSameish(VBasicDTypeKwd::LOGIC)) { return; }
        selp->dtypep(bitDtp);
    });
}

void createModules(const std::vector<EntityUnit>& entities, AstNetlist* rootp,
                   ModuleMap& modules) {
    for (const EntityUnit& entity : entities) {
        if (modules.count(entity.name)) continue;
        AstModule* const modp = new AstModule{entity.flp, entity.name, entity.libname};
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
            if (port.isView || !lowering.unconstrainedPort(entity, port)) continue;
            design.unconstrainedPorts.emplace(&entity, &port);
            break;
        }
    }
}

//! Record the physical unit names of every package and entity, each with the multiple of
//! its type's step unit. A generic default is lowered before the declarations of the unit
//! that owns it, so a literal's unit has to be findable among types not elaborated yet.
void collectPhysicalUnits(const DesignLibrary& library, Design& design) {
    const auto scan = [&design](const std::vector<TypeDecl>& types) {
        for (const TypeDecl& decl : types) {
            if (decl.kind == TypeDecl::PHYSICAL) addPhysicalUnits(decl, design);
        }
    };
    for (const PackageUnit& pkg : library.packages) scan(pkg.types);
    for (const EntityUnit& entity : library.entities) scan(entity.types);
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

}  // namespace vhdlnative
