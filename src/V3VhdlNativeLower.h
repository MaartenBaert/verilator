// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Self-contained VHDL frontend: lowering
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

#ifndef VERILATOR_V3VHDLNATIVELOWER_H_
#define VERILATOR_V3VHDLNATIVELOWER_H_

#include "config_build.h"
#include "verilatedos.h"

#include "V3Container.h"
#include "V3VhdlGenerics.h"
#include "V3VhdlNativeAst.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class AstCell;
class AstConst;
class AstIf;
class AstInitialStatic;
class AstModule;
class AstNetlist;
class AstNode;
class AstNodeDType;
class AstNodeModule;
class AstPackage;
class AstVar;
class V3Number;
class FileLine;

namespace vhdlnative {

class VType;
struct StandardTypes;

//! Module created for each entity, so instances can bind to it by name
using ModuleMap = std::map<std::string, AstModule*>;

//! Type whose index ranges one instantiation gives to each unconstrained entity port
using PortBoundsMap = std::map<std::string, std::shared_ptr<VType>>;

//! Cache key for one specialized entity module. Each part has a distinct meaning so
//! coverage tests never depend on a raw string prefix.
struct SpecKey final {
    std::string entity;  // Folded entity name
    std::string portPart;  // Canonical "|ports|..." text, empty when no ports were bound
    std::string arch;  // Folded architecture name
    std::string genericPart;  // Canonical "|name=value..." text
};
struct SpecKeyLess final {
    bool operator()(const SpecKey& a, const SpecKey& b) const {
        return std::tie(a.entity, a.portPart, a.arch, a.genericPart)
               < std::tie(b.entity, b.portPart, b.arch, b.genericPart);
    }
};

//! Elaborated package declarations, shared by every unit that uses them
class PackageTable final {
public:
    struct Impl;  // Elaborated packages, private to the lowering stage

    PackageTable();
    ~PackageTable();
    PackageTable(const PackageTable&) = delete;
    PackageTable& operator=(const PackageTable&) = delete;

    Impl& impl() { return *m_implp; }
    const Impl& impl() const { return *m_implp; }

private:
    std::unique_ptr<Impl> m_implp;  // Elaborated package declarations
};

struct Design;
class VType;

//! Elaborate the declarative parts of all packages
void lowerPackages(const DesignLibrary& library, AstNetlist* rootp, PackageTable& table,
                   Design& design) VL_MT_DISABLED;

//! A name as the AST has it: the other characters of an extended identifier are encoded
std::string encodedName(const std::string& name) VL_MT_DISABLED;

//! Create the module of every entity, so an instance can bind before it is lowered. `nameOf` gives
//! the name of the module.
void createModules(const std::vector<EntityUnit>& entities, AstNetlist* rootp, ModuleMap& modules,
                   const std::function<std::string(const std::string&)>& nameOf) VL_MT_DISABLED;

struct NodeDeleter final {
    void operator()(AstNode* nodep) const VL_MT_DISABLED;
};

//! Something to check at run time, as often as one process does
struct RunCheckSite final {
    FileLine* flp;  // Source location
    std::string key;  // The same for one place in the source in every process of a module
    std::string text;  // What to report, with a place for each value
    std::string what;  // What to report along with the number of times
    std::unique_ptr<AstVar, NodeDeleter> flagp;  // Whether it is wrong, until it is placed
    std::vector<std::unique_ptr<AstVar, NodeDeleter>> valueps;  // The values to report
    bool holds = false;  // See RunCheck
    bool starts = false;  // The flag has to be cleared before anything runs
    bool placed = false;  // A process has it
};
//! A check, for which a process has a mark until its end
struct RunCheck final {
    static constexpr std::size_t GUARD = SIZE_MAX;
    std::size_t site;  // Index of its RunCheckSite, or GUARD if it is for other checks
    std::unique_ptr<AstIf, NodeDeleter> stmtp;  // Sets the flag
    bool holds;  // The flag tells what the last run found. Else a run only sets it, as an edge
                 // does.
};

//! Design context shared by every lowering of one run. Entities whose generics lack
//! a default get a module per generic binding; the specializations are cached by key.
struct Design final {
    std::shared_ptr<Declarations> declarations;  // Of the binder
    std::shared_ptr<const Metavalues> metavalues;  // Of the binder
    // The declaration of a variable, null for a copy of a value that cannot hold a '-'
    std::unordered_map<const AstVar*, const Declaration*> declarationps;
    // What the type of a variable is, if Verilog has none like it
    std::unordered_map<const AstVar*, std::string> notInVerilog;
    // The value of each input with a default, null if it is not known. Verilog may leave it open.
    std::unordered_map<const AstVar*, std::shared_ptr<V3Number>> inputDefaults;
    // For a copy of a pattern, the variable that tells where the '-' are
    std::unordered_map<const AstVar*, AstVar*> dontCareps;
    // Variables that no statement uses. Others could get their addresses while tables have them.
    std::vector<std::unique_ptr<AstVar, NodeDeleter>> unusedps;
    std::shared_ptr<const StandardTypes> standard;  // Those that the lowering makes itself
    const std::vector<PackageUnit>* packageUnitsp = nullptr;  // All specifications and bodies
    std::unordered_map<const AstVar*, AstPackage*> packageSignals;  // Where each one is
    // What the data types of records and arrays stand for, see markShapes
    std::unordered_map<const AstNodeDType*, std::shared_ptr<const VType>> shapes;
    std::unordered_map<std::string, const EntityUnit*> entities;  // Folded entity name -> entity
    // Folded entity name -> default architecture
    std::unordered_map<std::string, const Architecture*> archs;
    // Folded entity name -> folded architecture name -> architecture
    std::unordered_map<std::string, std::map<std::string, const Architecture*>> archsByName;
    // (entity, architecture) selected by an instance -> the module lowered with it
    std::map<std::pair<std::string, std::string>, AstModule*> archModules;
    std::map<SpecKey, AstModule*, SpecKeyLess> specializations;  // Binding key -> module
    std::unordered_set<std::string> instantiated;  // Entities named by at least one instance
    // (parent, child) entity pairs where the child also reaches the parent through its own
    // instances, so the child is not made a non-top by this instance
    std::set<std::pair<std::string, std::string>> recursiveEdges;
    // Signals whose type has no resolution function, in any unit: at most one driver across
    // the design (IEEE 1076-2008 6.4.2.3). A package signal is driven from every unit.
    std::set<AstVar*> unresolvedSignals;
    std::set<const AstVar*> startConstps;  // Constants whose value is computed at the start
    // Static initial values of package signals, which a declaration in any unit may read
    std::map<const AstVar*, AstConst*> packageSignalValues;
    // Declared initial values of outputs that the model leaves out, as logic drives the output
    // from the start. Null if the value is not known.
    std::map<const AstVar*, std::shared_ptr<V3Number>> droppedInitials;
    // The data types of null arrays. A node cannot be 0 bits wide, so they have one bit, and
    // only the type tells such a value, a constant 0, from a one-element vector.
    std::unordered_set<const AstNodeDType*> nullDtypes;
    // The declared type of every signal, whose AST data type is a flat vector
    std::unordered_map<const AstVar*, std::shared_ptr<VType>> signalTypes;
    // A value without the length of its target, an object that is too large, or a static integer
    // that does not fit. It is an error only in a module that is part of the design: a module
    // lowered with the defaults of its generics may not be.
    struct LengthError final {
        const AstNode* modp;  // Module of the value, null in a package
        FileLine* flp;  // Source location
        std::string message;  // What to report
        bool unsupported = false;  // A limit of this frontend
    };
    std::vector<LengthError> lengthErrors;  // Reported once all instances are known
    //! An instance in a module of the design. Only these count: a module may not be linked yet.
    struct Instance final {
        const AstNodeModule* parentp;  // The module that has it
        AstCell* cellp;  // The instance
        AstNodeModule* modp;  // What it is an instance of
        bool bound;  // A bind adds it
    };
    std::vector<Instance> instances;  // Those of both languages, once all are known
    std::vector<AstNodeModule*> moduleps;  // Those of this frontend, once all are lowered
    std::map<std::string, const Region*>
        regionps;  // Of the architecture, by the module's origName
    // Constants without a value yet, whose declaration gives the index ranges
    std::unordered_map<const Declaration*, std::shared_ptr<VType>> deferredConstants;
    std::unordered_set<std::string> baseUsed;  // Entities whose base module an instance binds to
    // Modules with the defaults of the generics, which are only lowered when an instance uses
    // them: these defaults may be values that the architecture does not accept
    std::map<AstModule*, const Architecture*> postponed;
    // First port of each entity whose index ranges are those of the actual, not the entity's
    std::unordered_map<const EntityUnit*, const PortDecl*> unconstrainedPorts;
    // Names some external name reads as a constant, which then needs a variable to be found
    std::set<std::string> externalConstants;
    std::set<std::string> forcedExternals;  // Names of the signals that external names force
    std::set<std::string> readAttributes;  // See DesignLibrary
    std::set<std::string> subEntities;  // Entities that some architecture instantiates
    //! Bits of a variable that a process reads or drives
    struct SignalUse final {
        AstVar* varp;  // The variable
        int lsb;  // Least significant bit
        int width;  // Number of bits, or of those that an index may select
    };
    //! What a process is, as decided where it is emitted
    struct ProcessInfo final {
        enum Kind : uint8_t {
            LOGIC,  // Runs on every change of what it reads: combinational logic or a latch
            REGISTER,  // Runs on the edges of its clocks and on asynchronous controls
            ASSOCIATION,  // Connects a port to its actual, which takes no delta
            OTHER  // Has no hardware, and is reported as such where it is found
        } kind;
        std::vector<SignalUse> clocks;  // Signals whose events it tests
        // REGISTER: what it reads in a run on a clock, and drives in one
        std::vector<SignalUse> reads;
        std::vector<SignalUse> writes;
        // REGISTER: the same for a run without an event of a clock
        std::vector<SignalUse> asyncReads;
        std::vector<SignalUse> asyncWrites;
        // An association, or a concurrent statement, that gives all it drives a value in each run
        bool continuous;
    };
    //! Every process with a sensitivity. One without an entry is not known to the audit
    std::unordered_map<const AstNode*, ProcessInfo> processes;
    std::unordered_set<const AstVar*> sharedVariables;  // Variables declared outside processes
    AstVar* startVarp = nullptr;  // See newStartRef
    std::vector<RunCheckSite> runCheckSites;
    std::unordered_map<const AstVar*, std::size_t> runCheckFlags;  // The site of each flag
    //! What the checks compute for themselves, null once it is in a module
    std::unordered_map<const AstVar*, std::unique_ptr<AstVar, NodeDeleter>> runCheckOperandps;
    std::vector<RunCheck> runChecks;
    //! A place whose simulation may differ from the synthesized logic. Reported once all
    //! instances are known, as lengthErrors.
    struct AuditNote final {
        const AstNode* modp;  // Module of the place, null in a package
        V3ErrorCode code;  // VHDLAUDIT, VHDLCASE, VHDLSENS or VHDLUNCHECKED
        FileLine* flp;  // Source location
        std::string message;  // What to report
    };
    std::vector<AuditNote> auditNotes;
    //! An instance of a component that gets an entity because of its name
    struct ComponentUse final {
        const AstNodeModule* modp;  // The module that has it
        FileLine* flp;  // Source location
        std::string entity;  // Folded name
    };
    std::vector<ComponentUse> componentUses;
    std::unordered_set<const FileLine*> notedRanges;  // Places with a note by noteRange
    // Concurrent assignments of only 'H' and 'L', which are pulls -> their levels, one for all or
    // one a bit
    std::unordered_map<const AstNode*, std::string> pulls;
    std::unordered_set<const AstVar*> resolvedps;  // Set by findResolvedSignals
    std::unordered_set<const AstVar*> weakDefaultps;  // Ports with an 'H' or 'L' in the default
    // Targets of variable assignments, which are no drivers as those of a signal are
    std::unordered_set<const AstVar*> variableps;
    // Subprograms that no package publishes under their declaration, as they are in another one or
    // in a generic package: the body, or the declaration if it has none
    std::unordered_map<const Declaration*, const SubprogramDecl*> unpublishedSubprograms;
    //! An assignment of a signal to itself. With another driver, it takes over what that gives.
    struct Hold final {
        const AstVar* varp;
        VIntervalSet<uint64_t> bits;
        FileLine* flp;  // Source location
        bool off;  // It runs without a clock edge
    };
    std::vector<Hold> holds;
    // Signals whose 'driving_value is read, and where
    std::vector<std::pair<const AstVar*, FileLine*>> drivingValues;
    bool realElements = false;  // Some object has a real element
    // Values on their way to the pending transactions of a driver, where a 'Z' would be lost, and
    // the variable that gets them after the delay
    std::unordered_map<const AstVar*, const AstVar*> delayedValueps;
    std::unordered_set<const AstNode*> startValueps;  // Where such a driver starts as its signal
    bool timedUpdates = false;  // See DesignLibrary
    //! A module with the ports of a component, which stands for a Verilog module while the design
    //! is lowered
    struct Foreign final {
        //! Value of a generic. An integer or a boolean has no width there.
        struct Generic final {
            std::shared_ptr<AstConst> valuep;
            bool hasNul = false;  // A string with a NUL character
        };
        AstModule* standInp;  // That module
        std::string name;  // Name that VHDL gives the Verilog module
        const ComponentDecl* componentp;  // The component
        std::string label;  // Of the instance
        FileLine* flp;  // Of the instance
        std::map<std::string, Generic> generics;  // Of the component
        AstNodeModule* modp = nullptr;  // The Verilog module
        std::map<std::string, std::string> names{};  // Its name for each generic and port
    };
    std::map<std::string, Foreign> foreigns;  // By the name of the module that stands for it
    int specSeq = 0;  // Disambiguates the specialized module names
    // Specializations of one entity active on the lowering stack, by folded entity name
    std::unordered_map<std::string, int> specActive;
};

//! Lower an entity with the generics that Verilog gives it. The module, or null after an error.
AstModule* lowerForVerilog(AstNetlist* rootp, const EntityUnit& entity,
                           const V3VhdlGenerics::Variant& variant, const PackageTable& table,
                           const ModuleMap& modules, Design& design) VL_MT_DISABLED;

//! Whether a successful specialization of this entity exists. withPorts restricts the
//! test to unconstrained-port specializations; otherwise all specializations count.
inline bool specializationCovers(const Design& design, const std::string& entity, bool withPorts) {
    return std::any_of(design.specializations.begin(), design.specializations.end(),
                       [&](const auto& entry) {
                           return entry.second && entry.first.entity == entity
                                  && (!withPorts || !entry.first.portPart.empty());
                       });
}

//! Whether an entity's base module needs an instance's generic or port bindings
bool entityNeedsSpecialization(const EntityUnit& entity, const Design& design);

//! Record the entities whose ports take index ranges from their actuals
void collectUnconstrainedPorts(const DesignLibrary& library, AstNetlist* rootp,
                               const PackageTable& table, Design& design) VL_MT_DISABLED;

//! Record the physical unit names declared by the packages and entities of the library

//! Point every reference to a package signal at its package, which the references of one
//! unit cannot name themselves
void linkPackageSignalRefs(AstNetlist* rootp, const Design& design) VL_MT_DISABLED;
//! Type each one-bit select as `bit`, as the optimizer does for the one-bit values it builds,
//! so two selects of one bit compare equal wherever it merges them
void normalizeBitSelects(AstNetlist* rootp) VL_MT_DISABLED;
//! Remember the parts of the variables that are records or arrays, for V3Decompose
void markShapes(AstNetlist* rootp, const Design& design) VL_MT_DISABLED;

//! Report every unresolved signal that more than one emitted statement drives
void checkDrivers(AstNetlist* rootp, const Design& design) VL_MT_DISABLED;

//! Report a 'driving_value of a signal that has several drivers
void checkDrivingValues(AstNetlist* rootp, const Design& design) VL_MT_DISABLED;

//! Assign the bits of a double where the target is a real element of an array or record
void packRealTargets(AstNode* rootp, const Design& design) VL_MT_DISABLED;

//! Find the signals that V3Tristate resolves: each inout port, what a statement may release or
//! pull, and what is connected to such a port. An assignment from one is an ordinary driver.
//! Refuse the few of those that V3Tristate does not resolve as VHDL does.
void findResolvedSignals(AstNetlist* rootp, Design& design) VL_MT_DISABLED;

//! Leave out the default of a signal that V3Tristate resolves, which would take it for a driver.
//! It is the initial value of each driver (IEEE 1076-2008 14.7.3), and logic replaces that at
//! once.
void dropDefaults(AstNetlist* rootp, const Design& design,
                  const std::vector<AstNodeModule*>& topps) VL_MT_DISABLED;

//! Let a variable pass on a 'Z' to a signal
void lowerHighZVariables(AstNetlist* rootp, const Design& design) VL_MT_DISABLED;

//! Give each inout port a four-state data type, as a net has to have
void makeInoutsFourState(AstNetlist* rootp) VL_MT_DISABLED;

//! Let several drivers of a signal that may be 'Z' resolve
void resolveHighZDrivers(AstNetlist* rootp, const Design& design) VL_MT_DISABLED;

//! Leave out `x <= x` where nothing else drives x: it keeps its value, and V3Const refuses a
//! wire that drives itself
void removeSelfAssigns(AstNetlist* rootp,
                       const std::vector<AstNodeModule*>& modules) VL_MT_DISABLED;

//! Report the registers whose value may depend on the order of delta cycles, and processes that
//! are not provably a function or a register
void auditTiming(const Design& design, const std::vector<AstNodeModule*>& topps) VL_MT_DISABLED;

//! Turn off the warnings of Verilator that follow from a rule of Verilog, or that name what the
//! source does not have
void quietForeignRules(const std::vector<AstNodeModule*>& modules) VL_MT_DISABLED;

//! Turn each process that is provably combinational into a combinational block. Report any other
//! one without a clock that a clock depends on.
void makeCombProcesses(AstNetlist* rootp, Design& design,
                       const std::vector<AstNodeModule*>& topps) VL_MT_DISABLED;

//! Put the checks of --runtime-check-index and --runtime-check-resize in the place of their marks
void addRunChecks(Design& design) VL_MT_DISABLED;

//! Lower one entity/architecture pair into the module created for its entity. False
//! if the entity's generics have no defaults to elaborate, and no binding supplied
bool lower(AstNetlist* rootp, const EntityUnit& entity, const Architecture& arch, AstModule* modp,
           const PackageTable& table, const ModuleMap& modules, Design& design,
           const PortBoundsMap* portBoundsp = nullptr) VL_MT_DISABLED;

}  // namespace vhdlnative

#endif  // Guard
