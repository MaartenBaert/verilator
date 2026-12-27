// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend lowering: internal declarations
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
#ifndef VERILATOR_V3VHDLNATIVELOWERIMPL_H_
#define VERILATOR_V3VHDLNATIVELOWERIMPL_H_

#include "config_build.h"
#include "verilatedos.h"

#include "V3Global.h"
#include "V3VhdlNativeLower.h"
#include "V3VhdlNativeTypes.h"

#include <array>
#include <cstdio>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vhdlnative {

//! Maximum iterations folded out of a static loop or generate
static constexpr int64_t MAX_FOLD_ITERATIONS = 4096;
//! Maximum loop iterations of a call that is evaluated (Lowering::evaluate)
static constexpr int64_t MAX_EVAL_ITERATIONS = 1 << 20;
static constexpr int MAX_RECURSION_DEPTH = 64;  // Nested inlinings of one function
//! Largest value that is copied into each place that reads it; a larger one is held in a
//! temporary where statements can run
static constexpr int MAX_LOCAL_VALUE_NODES = 32;
//! Largest number of unknowns in the recorded value of a variable. Each iteration of an unrolled
//! loop that sums elements would otherwise add one.
static constexpr std::size_t MAX_KNOWN_TERMS = 16;
//! Maximum width of a constant folded into a memory image
static constexpr int MAX_FOLD_CONST_WIDTH = 1 << 20;
//! Maximum width of one array object, so a size the model cannot hold fails at its declaration
static constexpr int64_t MAX_TYPE_WIDTH = 1 << 28;
//! Maximum number of values an integer choice range expands to; a wider one is a comparison,
//! so a design with many wide ranges does not turn into that many case items
static constexpr int64_t MAX_EXPANDED_RANGE_VALUES = 16;
//! Maximum number of case items one choice range expands to on any other selector
static constexpr int64_t MAX_CHOICE_RANGE_VALUES = 1 << 16;

struct AliasInfo final {
    const Expr* designatorp = nullptr;  // Aliased object, slice or subprogram
    VType type;  // Subtype of the alias; see hasType
    bool hasType = false;  // The alias has a subtype indication
    // Where the designator is written, which gives its names their meaning
    std::string unit;  // Package that publishes the alias, or empty
    int part = -1;  // Index in m_localParts of the nested part that declares it, or -1
    bool inlined = false;  // An inlined body declares it, whose scope is the current one
};

//! A signal a package declares. The variable lives in the package's own module, so
//! every unit that sees the signal reads and drives that one variable.
struct PackageSignal final {
    AstVar* varp = nullptr;  // The signal
    AstPackage* pkgp = nullptr;  // Package holding the signal
    VType type;  // Resolved type of the signal
};

struct PackageInfo final {
    std::map<std::string, AliasInfo> aliases;  // Aliases by folded name
    std::map<std::string, PackageSignal> signals;  // Signals by folded name
    std::map<std::string, VType> types;  // Declared types by folded name
    std::map<std::string, int64_t> consts;  // Integer constants by folded name
    std::map<std::string, AstConst*> constValues;  // Typed constants by folded name
    std::map<std::string, VType> constTypes;  // Type of each typed constant
    std::map<std::string, AstConst*> enumConsts;  // Enumeration literals by folded name
    std::set<std::string> ambiguousLiterals;  // Literals declared by more than one type
    std::map<std::string, double> realConsts;  // Elaboration-time reals, by folded name
    std::vector<const SubprogramDecl*> subprograms;  // Prototypes and bodies, by declaration
    std::map<std::string, const ComponentDecl*> components;  // Folded name -> declaration
    std::vector<std::pair<std::string, std::string>> uses;  // Packages its `use` made visible
    std::vector<const AliasDecl*> subprogramAliases;  // Synonyms, re-registered on import
    std::vector<std::unique_ptr<AstConst>> owned;  // Owns the constants above
    std::set<std::string> declared;  // Names the specification declares, which are the public ones
    // What only the body declares: visible in the package's own bodies and to no user of the
    // package (IEEE 1076-2008 12.2)
    std::unique_ptr<PackageInfo> privatep;
};

struct PackageTable::Impl final {
    std::map<std::string, PackageInfo> packages;  // Folded package name -> contents
};

//! Statically bound value of one generic actual
struct GenericBinding final {
    bool isInt = false;  // Value is an integer, in intValue
    int64_t intValue = 0;  // Integer value, when isInt
    bool isReal = false;  // Value is a real, in realValue
    double realValue = 0.0;  // Real value, when isReal
    bool isString = false;  // Value is a string, in stringValue
    std::string stringValue;  // String value, when isString
    bool isType = false;  // Actual is a type mark, in typeValue
    VType typeValue;  // The actual type mark of a generic type parameter
    bool hasValueType = false;  // Whether valueType is set
    VType valueType;  // The declared type, specialized by the actual's bounds
    AstConst* valuep = nullptr;  // Typed constant; cloned when registered, else owned here
    const SubprogramDecl* subp = nullptr;  // The actual of a generic subprogram parameter
};
using GenericBindings = std::map<std::string, GenericBinding>;

//! A serial no layer ever reuses, so an identity names a layer even after it is freed.
//! Serials start at 1: 0 is the identity of a table with no frozen entries.
inline size_t nextLayerSerial() {
    static size_t next = 1;
    return next++;  // The lowerer is single-threaded
}

//! A table whose snapshot costs O(written): the entries in force are an immutable chain of
//! layers plus an overlay of entries written since the last snapshot. A snapshot moves the
//! overlay into a new layer the snapshot and the table share, so neither copies entries.
template <typename Map>
class LayeredMap final {
public:
    using Key = typename Map::key_type;
    using Value = typename Map::mapped_type;

    using Entry = typename Map::value_type;  //!< A key and its value, as find returns it
    using const_iterator = const Entry*;  //!< find result; null is end()

    LayeredMap() = default;

    //! The entry `key` names, or end() if the table has none
    const_iterator find(const Key& key) const {
        const auto overlayIt = m_overlay.find(key);
        if (overlayIt != m_overlay.end()) return &*overlayIt;
        if (m_erased.count(key)) return end();
        for (const Layer* layerp = m_basep.get(); layerp; layerp = layerp->parentp.get()) {
            const auto it = layerp->entries.find(key);
            if (it != layerp->entries.end()) return &*it;
            if (layerp->erased.count(key)) return end();
        }
        return end();
    }
    static constexpr const_iterator end() { return nullptr; }
    size_t count(const Key& key) const { return find(key) ? 1 : 0; }
    //! A writable entry, seeded with the value the table shows so that a caller mutating
    //! it through the reference builds on that value; an erased key has none to seed from
    Value& operator[](const Key& key) {
        const auto overlayIt = m_overlay.find(key);
        if (overlayIt != m_overlay.end()) return overlayIt->second;
        const_iterator const basep = find(key);
        Value& value
            = basep ? m_overlay.emplace(key, basep->second).first->second : m_overlay[key];
        m_erased.erase(key);
        return value;
    }
    void erase(const Key& key) {
        m_overlay.erase(key);
        if (find(key)) m_erased.insert(key);
    }
    void clear() {
        m_basep.reset();
        m_overlay.clear();
        m_erased.clear();
    }
    //! Whether a write since the last snapshot has not been frozen yet
    bool pending() const { return !m_overlay.empty() || !m_erased.empty(); }
    //! Snapshot the entries in force; this table and the snapshot both continue from them
    LayeredMap snapshot() {
        LayeredMap snap;
        if (m_overlay.empty() && m_erased.empty()) {
            snap.m_basep = m_basep;  // Nothing was written since the last snapshot
            return snap;
        }
        auto layerp = std::make_shared<Layer>();
        layerp->serial = nextLayerSerial();
        layerp->parentp = std::move(m_basep);
        layerp->entries = std::move(m_overlay);
        layerp->erased = std::move(m_erased);
        layerp->depth = (layerp->parentp ? layerp->parentp->depth : 0) + 1;
        if (layerp->depth > MAX_LAYERS) {
            // Lookups walk the chain, so collapse it before it grows long. The collapsed
            // chain stays owned here: an entry pointer taken before this snapshot must
            // not dangle.
            auto flattenedp = std::make_shared<Layer>();
            flattenedp->serial = nextLayerSerial();
            flattenedp->entries = layerp->merge();
            flattenedp->retiredp = std::move(layerp);
            layerp = std::move(flattenedp);
        }
        m_basep = layerp;
        snap.m_basep = std::move(layerp);
        m_overlay.clear();
        m_erased.clear();
        return snap;
    }
    //! Visit every entry in force, in key order. `fn` must not keep a reference to an
    //! entry: the merged view it walks is a temporary.
    template <typename Fn>
    void forEach(Fn fn) const {
        const Map merged = materialize();
        for (const auto& entry : merged) fn(entry);
    }
    //! Identity of the frozen entries: equal only for tables that share them, and never
    //! reused by a later layer, so a freed layer cannot impersonate one
    size_t identity() const { return m_basep ? m_basep->serial : 0; }
    //! The entries in force, in key order
    Map materialize() const {
        Map merged = m_basep ? m_basep->merge() : Map{};
        for (const Key& key : m_erased) merged.erase(key);
        for (const auto& entry : m_overlay) merged[entry.first] = entry.second;
        return merged;
    }

private:
    struct Layer final {
        std::shared_ptr<const Layer> parentp;  // Entries this layer was written over
        //! The chain this layer collapsed, kept alive so pointers into it stay valid
        std::shared_ptr<const Layer> retiredp;
        size_t serial = 0;  // Identity of this layer, unique for the whole run
        Map entries;  // Entries written since the parent
        std::set<Key> erased;  // Keys this layer hides from the parent
        int depth = 1;  // Layers to the root of the chain
        //! The entries of this layer's chain, in key order
        Map merge() const {
            std::vector<const Layer*> chain;
            for (const Layer* layerp = this; layerp; layerp = layerp->parentp.get()) {
                chain.push_back(layerp);
            }
            Map merged;
            std::set<Key> shadowed;
            for (const Layer* layerp : chain) {
                for (const auto& entry : layerp->entries) {
                    if (!shadowed.count(entry.first)) merged.emplace(entry.first, entry.second);
                }
                for (const auto& entry : layerp->entries) shadowed.insert(entry.first);
                shadowed.insert(layerp->erased.begin(), layerp->erased.end());
            }
            return merged;
        }
    };
    static constexpr int MAX_LAYERS = 32;  // A deeper chain is collapsed at the next snapshot
    std::shared_ptr<const Layer> m_basep;  // Entries frozen by earlier snapshots
    Map m_overlay;  // Entries written since the last snapshot
    std::set<Key> m_erased;  // Keys erased from the layers
};

//! The set counterpart of LayeredMap
template <typename Set>
class LayeredSet final {
public:
    using Key = typename Set::value_type;

    LayeredSet() = default;

    size_t count(const Key& key) const {
        if (m_inserted.count(key)) return 1;
        if (m_erased.count(key)) return 0;
        for (const Layer* layerp = m_basep.get(); layerp; layerp = layerp->parentp.get()) {
            if (layerp->entries.count(key)) return 1;
            if (layerp->erased.count(key)) return 0;
        }
        return 0;
    }
    template <typename It>
    void insert(It first, It last) {
        for (; first != last; ++first) insert(*first);
    }
    void insert(const Key& key) {
        m_erased.erase(key);
        m_inserted.insert(key);
    }
    void erase(const Key& key) {
        m_inserted.erase(key);
        if (count(key)) m_erased.insert(key);
    }
    void clear() {
        m_basep.reset();
        m_inserted.clear();
        m_erased.clear();
    }
    //! Whether a write since the last snapshot has not been frozen yet
    bool pending() const { return !m_inserted.empty() || !m_erased.empty(); }
    LayeredSet snapshot() {
        LayeredSet snap;
        if (m_inserted.empty() && m_erased.empty()) {
            snap.m_basep = m_basep;
            return snap;
        }
        auto layerp = std::make_shared<Layer>();
        layerp->serial = nextLayerSerial();
        layerp->parentp = std::move(m_basep);
        layerp->entries = std::move(m_inserted);
        layerp->erased = std::move(m_erased);
        layerp->depth = (layerp->parentp ? layerp->parentp->depth : 0) + 1;
        if (layerp->depth > MAX_LAYERS) {
            auto flattenedp = std::make_shared<Layer>();
            flattenedp->serial = nextLayerSerial();
            flattenedp->entries = layerp->merge();
            flattenedp->retiredp = std::move(layerp);
            layerp = std::move(flattenedp);
        }
        m_basep = layerp;
        snap.m_basep = std::move(layerp);
        m_inserted.clear();
        m_erased.clear();
        return snap;
    }
    //! Identity of the frozen entries: equal only for tables that share them, and never
    //! reused by a later layer, so a freed layer cannot impersonate one
    size_t identity() const { return m_basep ? m_basep->serial : 0; }
    //! The entries in force, in key order
    Set materialize() const {
        Set merged = m_basep ? m_basep->merge() : Set{};
        for (const Key& key : m_erased) merged.erase(key);
        merged.insert(m_inserted.begin(), m_inserted.end());
        return merged;
    }

private:
    struct Layer final {
        std::shared_ptr<const Layer> parentp;  // Entries this layer was written over
        //! The chain this layer collapsed, kept alive so pointers into it stay valid
        std::shared_ptr<const Layer> retiredp;
        size_t serial = 0;  // Identity of this layer, unique for the whole run
        Set entries;  // Entries written since the parent
        std::set<Key> erased;  // Keys this layer hides from the parent
        int depth = 1;  // Layers to the root of the chain
        Set merge() const {
            std::vector<const Layer*> chain;
            for (const Layer* layerp = this; layerp; layerp = layerp->parentp.get()) {
                chain.push_back(layerp);
            }
            Set merged;
            std::set<Key> shadowed;
            for (const Layer* layerp : chain) {
                for (const Key& key : layerp->entries) {
                    if (!shadowed.count(key)) merged.insert(key);
                }
                shadowed.insert(layerp->entries.begin(), layerp->entries.end());
                shadowed.insert(layerp->erased.begin(), layerp->erased.end());
            }
            return merged;
        }
    };
    static constexpr int MAX_LAYERS = 32;  // A deeper chain is collapsed at the next snapshot
    std::shared_ptr<const Layer> m_basep;  // Entries frozen by earlier snapshots
    Set m_inserted;  // Entries written since the last snapshot
    std::set<Key> m_erased;  // Keys erased from the layers
};

//! A signal whose event a process tests. The tests refer to variables that stand for the
//! outcome, as what resumes the process is only decided once its whole body is known.
struct EventTest final {
    AstNodeExpr* signalp;  // Static name of the signal
    AstVar* eventp;  // Whether it has an event in this run
    AstVar* levelp;  // The value it changed to, as part of a test of its edge
    void deleteTree() const;
};
using EventTests = std::vector<EventTest>;

//! What is known about an integer: a constant plus a sum of unknowns with integer factors. An
//! unknown is a number that stands for one version of an object, or for an operation that is
//! not looked into, on known operands. It holds no name and no expression, so it means the same
//! wherever it is used. The arithmetic wraps, as that of the model does.
class KnownValue final {
    std::map<int, uint64_t> m_terms;  // Factor of each unknown, never 0
    uint64_t m_constant = 0;

public:
    KnownValue() = default;
    explicit KnownValue(int64_t constant)
        : m_constant{static_cast<uint64_t>(constant)} {}
    static KnownValue unknown(int number) {
        KnownValue value;
        value.m_terms.emplace(number, 1);
        return value;
    }
    KnownValue times(int64_t factor) const { return KnownValue{}.plus(*this, factor); }
    KnownValue minus(const KnownValue& other) const { return plus(other, -1); }
    KnownValue plus(const KnownValue& other, int64_t factor = 1) const {
        KnownValue sum = *this;
        sum.m_constant += other.m_constant * static_cast<uint64_t>(factor);
        for (const auto& term : other.m_terms) {
            uint64_t& sumFactor = sum.m_terms[term.first];
            sumFactor += term.second * static_cast<uint64_t>(factor);
            if (!sumFactor) sum.m_terms.erase(term.first);
        }
        return sum;
    }
    bool isConstant(int64_t& value) const {
        if (m_terms.empty()) value = static_cast<int64_t>(m_constant);
        return m_terms.empty();
    }
    std::size_t size() const { return m_terms.size(); }
    //! Equal for equal values
    std::string text() const {
        std::string out = std::to_string(m_constant);
        for (const auto& term : m_terms) {
            out += "+" + std::to_string(term.second) + "#" + std::to_string(term.first);
        }
        return out;
    }
};

class Lowering final {
    AstNetlist* const m_rootp;  // Netlist to emit into
    AstModule* m_modp = nullptr;  // Module being emitted
    struct VarInfo final {
        AstVar* varp = nullptr;  // Signal or variable this name denotes
        VType type;  // Resolved type of the name
        bool constant = false;  // A constant with a value only elaboration gives
        const Expr* initp = nullptr;  // The value of a constant that is a variable here
    };
    struct ScopeSave;
    //! A visible subprogram: its declaration and whether a process declared it
    struct SubprogramRef final {
        const SubprogramDecl* declp = nullptr;  // Declaration of the subprogram
        int part = -1;  // Index in m_localParts of the nested part that declares it, or -1
        int frame = -1;  // Active inline frame that owns it, or -1
        bool imported = false;  // Came from another unit, so a local homograph hides it
        bool ownSpec = false;  // This unit's own specification: the body completes it
        std::string unit;  // Package or package instance that publishes it, or empty
        //! What its body sees where a declarative part of an entity or process declares it.
        //! The actual of a generic subprogram points into the lowering of the parent.
        const ScopeSave* scopep = nullptr;
    };
    //! Module-level declarations a process hides, restored when it ends
    struct ScopeSave final {
        LayeredMap<std::map<std::string, VarInfo>> scope;  // Visible signals and ports
        LayeredMap<std::map<std::string, int64_t>> consts;  // Integer constants
        // Integer constants visible while registering types
        LayeredMap<std::map<std::string, int64_t>> preConsts;
        LayeredMap<std::map<std::string, double>> realConsts;  // Real constants
        LayeredMap<std::map<std::string, VType>> types;  // Declared types by folded name
        LayeredSet<std::set<std::string>> ambiguousTypes;  // Type names from two packages
        // Objects more than one use clause made visible, and the package each name came from
        LayeredSet<std::set<std::string>> ambiguousObjects;
        LayeredMap<std::map<std::string, std::string>> objectFrom;
        LayeredSet<std::set<std::string>> ambiguousLiterals;  // Literals from two types
        LayeredSet<std::set<std::string>> useImported;  // Names a use clause made visible
        LayeredMap<std::map<std::string, AstConst*>> constValues;  // Typed constants
        LayeredMap<std::map<std::string, VType>> constTypes;  // Type of each typed constant
        LayeredMap<std::map<std::string, AstConst*>> enumConsts;  // Enumeration literals
        // Visible subprograms by folded name
        LayeredMap<std::map<std::string, std::vector<SubprogramRef>>> subprograms;
        // Visible component declarations by folded name
        LayeredMap<std::map<std::string, const ComponentDecl*>> components;
        LayeredSet<std::set<std::string>> stdUses;  // Standard packages the clause names
        LayeredMap<std::map<std::string, AliasInfo>> aliases;  // Visible aliases
        LayeredSet<std::set<std::string>> imported;  // Names that came from a used package
    };
    //! What the bodies of a package see, valid only for the exports it came from
    struct PackageScope final {
        size_t serial = 0;  // Exports serial of the package table when it was built
        ScopeSave scope;  // The declarations a body of the package sees
    };
    //! A variable of a body that `evaluate` runs
    struct EvalVar final {
        AstConst* valuep;
        const int speculation = Speculation::innermost();  // Where the variable was made
        explicit EvalVar(AstConst* initp)
            : valuep{initp} {}
        ~EvalVar() { valuep->deleteTree(); }
        VL_UNCOPYABLE(EvalVar);
    };
    //! One name bound during subprogram inlining: an expression value, or an lvalue
    struct InlineBinding final {
        AstNodeExpr* exprp = nullptr;  // Bound expression, cloned at each use; null for a variable
        bool lvalue = false;  // exprp denotes a writable location (an out/inout parameter)
        bool readable = true;  // False for an out signal parameter, whose reads are rejected
        VType type;  // Resolved type of the bound value, for attributes of the name
        std::shared_ptr<EvalVar> evalp;  // Variable, which the bodies in its scope share
        AstNodeExpr* nodep() const { return evalp ? evalp->valuep : exprp; }
    };
    using InlineEnv = std::map<std::string, InlineBinding>;  // Bindings while inlining
    //! An active inlining: the body, the scope its callee captures, and its bindings
    struct InlineFrame final {
        const SubprogramDecl* declp = nullptr;  // The subprogram body being inlined
        ScopeSave liveScope;  // Grows with procedure locals
        InlineEnv* envp = nullptr;  // Bindings of this inlining
        int serial = 0;  // Tells the inlinings of a subprogram apart
    };
    //! Active bindings, referenced before the scope tables: a callee owns its map while
    //! its body lowers, so nested lowering sees it
    InlineEnv m_ownEnv;  // Bindings outside any inlining: always empty
    InlineEnv* m_inlinep = &m_ownEnv;  // Bindings of the innermost active inlining
    InlineEnv& activeEnv() { return *m_inlinep; }
    const InlineEnv& activeEnv() const { return *m_inlinep; }
    std::deque<InlineFrame> m_inlineFrames;  // Active inlinings, innermost last
    int m_inlineSeq = 0;  // Number of inlinings so far
    void pushInlineFrame(const SubprogramDecl* subp, InlineEnv& env) {
        m_inlineFrames.push_back(InlineFrame{subp, ScopeSave{}, &env});
        m_inlineFrames.back().serial = ++m_inlineSeq;
    }
    std::map<const SubprogramDecl*, int> m_functionDepth;  // Active inlinings of a subprogram
    std::set<std::string> m_foldedLines;  // Names of the line variables of evaluated bodies
    int m_recursiveCalls = 0;  // Recursive inlinings under the outermost call
    //! How a statement that `evaluate` runs ended
    enum class EvalEnd : uint8_t { NORMAL, EXIT, NEXT, RETURN, ERROR };
    int64_t m_evalIterations = 0;  // Loop iterations run under the outermost evaluated call
    std::string m_evalLabel;  // Loop label of the EXIT or NEXT being taken, empty for innermost
    AstConst* m_evalResultp = nullptr;  // Value of the RETURN being taken
    VType m_evalResultType;  // Its type
    //! What the calls of pure functions under the outermost evaluated one gave, by the function
    //! and the values of its formals. A null value is a failure.
    std::map<std::string, std::pair<std::shared_ptr<EvalVar>, VType>> m_evalResults;
    bool m_evaluating = false;  // Within `evaluate`
    //! With --debug-check: each call that may have an effect, in the expressions of one statement,
    //! has to be lowered once in the longest path
    class CallCheck final {
        friend class Lowering;
        using Counts = std::map<uint64_t, int>;  // By Expr::source
        Lowering& m_lowering;
        CallCheck* const m_outerp;
        std::map<uint64_t, const Expr*> m_calls;
        Counts m_counts;  // Of those that were evaluated
        std::set<uint64_t> m_skipped;
        static Counts countCalls(const AstNode* nodesp);
        void expect(const Expr& expr);

    public:
        CallCheck(Lowering& lowering, const std::vector<const Expr*>& exprps);
        ~CallCheck() { m_lowering.m_callCheckp = m_outerp; }
        void add(AstNodeStmt*& stmtsp);
        void finish() const;
        VL_UNCOPYABLE(CallCheck);
    };
    CallCheck* m_callCheckp = nullptr;  // Of the statement being lowered, if it has such calls
    //! The value of an expression that has copies (Expr::shared) and calls that may have an effect
    struct SharedValue final {
        std::shared_ptr<AstNodeExpr> valuep;  // A constant, or a read of a temporary
        VType type;
    };
    //! Those that the statement being lowered has evaluated
    std::map<uint64_t, SharedValue> m_shared;
    //! What is lowered while one exists only tells a type. The statements it calls are dropped and
    //! its changes of evaluated variables undone, so that it can be lowered again in its turn.
    class TypeProbe final {
        Lowering& m_lowering;
        TypeProbe* const m_outerp;
        CallCheck* const m_callCheckp;
        AstNodeStmt* const m_outerPendingp;
        std::vector<std::pair<std::shared_ptr<EvalVar>, AstConst*>> m_values;  // Before a change
        const std::map<uint64_t, SharedValue> m_shared;  // Those before

    public:
        explicit TypeProbe(Lowering& lowering)
            : m_lowering{lowering}
            , m_outerp{lowering.m_typeProbep}
            , m_callCheckp{lowering.m_callCheckp}
            , m_outerPendingp{lowering.takePendingStmts()}
            , m_shared{lowering.m_shared} {
            m_lowering.m_typeProbep = this;
            m_lowering.m_callCheckp = nullptr;
        }
        ~TypeProbe() {
            m_lowering.m_typeProbep = m_outerp;
            m_lowering.m_callCheckp = m_callCheckp;
            m_lowering.m_shared = m_shared;
            m_lowering.discardPendingStmts();
            m_lowering.m_pendingStmtp = m_outerPendingp;
            for (auto it = m_values.rbegin(); it != m_values.rend(); ++it) {
                std::swap(it->first->valuep, it->second);
                it->second->deleteTree();
            }
            if (!m_values.empty()) m_lowering.m_actualTypes.clear();
        }
        void noteChange(const std::shared_ptr<EvalVar>& evalp) {
            m_values.emplace_back(evalp, evalp->valuep->cloneTree(false));
        }
        VL_UNCOPYABLE(TypeProbe);
    };
    TypeProbe* m_typeProbep = nullptr;  // The innermost one
    bool m_evalReports = false;  // A report or a failing assert prevents evaluating its call
    //! What is tried need not work: nothing is reported, and what needs the result tells why there
    //! is none
    class Trying final {
        std::vector<Design::LengthError>& m_errors;  // Of the design
        const std::size_t m_found;  // Those found before
        const Speculation m_speculation;

    public:
        explicit Trying(Lowering& lowering)
            : m_errors{lowering.m_designp->lengthErrors}
            , m_found{m_errors.size()} {}
        ~Trying() { m_errors.resize(m_found); }
        bool failed() const { return m_speculation.failed() || m_errors.size() != m_found; }
        VL_UNCOPYABLE(Trying);
    };
    // Visible subprograms by folded name
    LayeredMap<std::map<std::string, std::vector<SubprogramRef>>> m_subprograms;
    // Visible components by folded name
    LayeredMap<std::map<std::string, const ComponentDecl*>> m_components;
    bool m_passive = false;  // Lowering the entity statement part, which may not assign
    ScopeSave m_moduleScope;  // Module declarative part, hidden by processes
    //! Scopes of the enclosing block, generate and process declarative parts, innermost last;
    //! a subprogram such a part declares evaluates against it
    std::deque<ScopeSave> m_localParts;
    //! Subprograms bound to this unit's generics, by the folded name of the generic
    std::map<std::string, SubprogramRef> m_genericActuals;
    int m_procVarSeq = 0;  // Disambiguates procedure local variables
    // Signals and ports by folded name
    LayeredMap<std::map<std::string, VarInfo>> m_scope;
    //! Statements produced while lowering an expression, emitted before the statement
    AstNodeStmt* m_pendingStmtp = nullptr;
    //! Whether statements can run here, before the one being lowered. Otherwise the value of each
    //! call is needed during elaboration.
    bool m_materializeLocals = false;
    //! While one exists, statements can run here
    class StatementSink final {
        Lowering& m_lowering;
        const bool m_outer;  // Whether they could before
        const bool m_outerReports;

    public:
        explicit StatementSink(Lowering& lowering)
            : m_lowering{lowering}
            , m_outer{lowering.m_materializeLocals}
            , m_outerReports{lowering.m_evalReports} {
            m_lowering.m_materializeLocals = m_lowering.m_evalReports = true;
        }
        ~StatementSink() {
            m_lowering.m_materializeLocals = m_outer;
            m_lowering.m_evalReports = m_outerReports;
        }
        VL_UNCOPYABLE(StatementSink);
    };
    int m_localVarSeq = 0;  // Distinguishes materialized locals of separate calls
    //! `sourcep` is what it assigns, as for noteWrites
    void addPendingStmt(AstNodeStmt* nodep, const Expr* sourcep = nullptr) {
        noteWrites(nodep, sourcep);
        m_pendingStmtp = m_pendingStmtp
                             ? AstNode::addNext<AstNodeStmt, AstNodeStmt>(m_pendingStmtp, nodep)
                             : nodep;
    }
    AstNodeStmt* takePendingStmts() {
        AstNodeStmt* const pendingp = m_pendingStmtp;
        m_pendingStmtp = nullptr;
        return pendingp;
    }
    //! Prepend the statements an inlined call produced to `bodyp`
    AstNodeStmt* takePendingFor(AstNodeStmt* bodyp) {
        AstNodeStmt* const pendingp = takePendingStmts();
        if (!pendingp) return bodyp;
        return bodyp ? AstNode::addNext<AstNodeStmt, AstNodeStmt>(pendingp, bodyp) : pendingp;
    }
    //! Whether the expression being lowered calls an impure function in a process or a body, which
    //! may change a variable that an operand before the call reads
    enum class Order : uint8_t { UNKNOWN, FREE, FIXED } m_order = Order::UNKNOWN;
    bool m_inProcess = false;  // Lowering the statements of a process
    void discardPendingStmts() {
        if (m_pendingStmtp) m_pendingStmtp->deleteTree();
        m_pendingStmtp = nullptr;
    }
    //! What is known about an object at the statement being lowered
    struct KnownObject final {
        int version = 0;  // The unknown that stands for its value since its last write
        KnownValue value;  // That value, as computed when it was written
    };
    //! Objects without an entry have a value nothing is known of. Reading one adds an entry,
    //! and only noteWrites changes what an entry says.
    using KnownObjects = LayeredMap<std::map<const AstVar*, KnownObject>>;
    mutable KnownObjects m_known;
    mutable int m_unknownSeq = 0;  // Unknowns made so far
    mutable std::map<std::string, KnownValue> m_values;  // Of operations, by what they compute
    mutable bool m_readsKnown = false;  // Take a variable for the constant that it holds
    //! What the statements lowered in this scope do to m_known ends with it. Their writes are
    //! noted once they are complete, as a part of whatever runs them.
    class KnownScope final {
        Lowering& m_lowering;
        const KnownObjects m_entry;

    public:
        explicit KnownScope(Lowering& lowering)
            : m_lowering(lowering)  // Need () or GCC 4.8 false warning
            , m_entry{lowering.m_known.snapshot()} {}
        ~KnownScope() { m_lowering.setKnown(m_entry); }
        VL_UNCOPYABLE(KnownScope);
    };
    void setKnown(const KnownObjects& known) {
        m_known = known;
        m_actualTypes.clear();  // The width of a slice may depend on it
    }
    //! Forget everything: other statements run before the next one, a loop repeats or a wait
    void forgetValues() {
        setKnown(KnownObjects{});
        m_values.clear();
    }
    void noteWrites(AstNodeStmt* stmtsp, const Expr* sourcep = nullptr);
    AstNodeStmt* lowerNoted(const Stmt& stmt, AstNodeStmt*& pendingp);
    KnownValue unknownOf(const std::string& key) const;
    AstNodeExpr* readKnown(AstNodeExpr* nodep) const;
    KnownValue valueOfVar(const AstVar* varp, bool recorded) const;
    KnownValue valueOfNode(AstNodeExpr* nodep, bool recorded) const;
    KnownValue valueOfName(const Expr& name, bool recorded) const;
    bool knowsValue(AstNodeExpr* exprp) const;
    AstNodeExpr* useKnownValues(AstNodeExpr* exprp) const;
    KnownValue valueOf(const Expr& expr, bool recorded, bool discrete) const;
    KnownValue valueOfPart(const Expr& expr, bool recorded, bool discrete) const;
    LayeredMap<std::map<std::string, int64_t>> m_consts;  // Integer constants by name
    //! Integer constants needed while registering types, before full declaration emission
    LayeredMap<std::map<std::string, int64_t>> m_preConsts;
    //! Elaboration-time real constants by folded name
    LayeredMap<std::map<std::string, double>> m_realConsts;
    //! A package specification constant whose initializer calls a subprogram with no body
    //! yet: the body's pass completes it
    struct DeferredConst final {
        // Declared (folded, spelling) names
        std::vector<std::pair<std::string, std::string>> names;
        const TypeSpec* typep = nullptr;  // Declared subtype indication
        const Expr* initp = nullptr;  // Initial value expression
        FileLine* flp = nullptr;  // Source location
        std::string owner;  // Unit that declared it: only that unit completes it
    };
    //! An object whose value before its first driver depends on what drives it
    struct DefaultObject final {
        AstVar* varp;
        VType type;
        AstNodeStmt* initp;  // Assignment of a port's declared default, null for the implicit one
    };
    std::vector<DefaultObject> m_defaultObjects;  // Of the module, until its drivers are known
    // Package constants whose initialization is deferred
    std::vector<DeferredConst> m_deferredConsts;
    std::string m_unitName;  // Unit being emitted, which owns its deferred constants
    //! Counts the packages emitted into the table, so a frozen inline visibility of one
    //! knows whether the package exports changed after it was taken
    size_t m_packageSerial = 1;
    int m_blockDepth = 0;  // Block statements around the construct being emitted
    std::string m_entityName;  // Folded name of the entity whose architecture is emitted
    std::string m_archName;  // Folded name of the architecture that is emitted
    LayeredMap<std::map<std::string, VType>> m_types;  // Declared types by folded name
    //! A type the declarative part deferred, with the sequence number of the part that
    //! deferred it: `resolveType` registers one at its first use, once the emitter has
    //! computed the constant its constraint names, and only its own part may finish it
    struct DeferredType final {
        const TypeDecl* declp;  // Type declaration that was deferred
        size_t seq;  // Sequence number of the part that deferred it
    };
    std::map<std::string, DeferredType> m_deferredTypes;  // Deferred types by folded name
    size_t m_deferSeq = 0;  // Sequence number of the part being registered
    LayeredMap<std::map<std::string, AstConst*>> m_constValues;  // Typed constants
    LayeredMap<std::map<std::string, VType>> m_constTypes;  // Type of each typed constant
    //! The generic bindings of the instance whose port map lowers, so a port default
    //! that names the entity's own generics sees the values this instance binds
    GenericBindings m_instanceBindings;
    //! One value inside a subprogram that reads a file at elaboration
    struct FileVal final {
        int64_t i = 0;  // INTEGER value, or a line's read cursor
        int width = 0;  // Width of a vector value
        std::string bits;  // Vector value, most significant bit first
        std::string text;  // STRING or LINE value
        std::map<size_t, std::string> elems;  // Image elements by index
    };
    struct FileReader final {
        std::ifstream in;  // Stream reading the file
        bool eof = false;  // End of file reached
    };
    using FileVals = std::map<std::string, FileVal>;
    using FileReaders = std::map<std::string, FileReader>;
    AstNodeExpr* evalFileInit(const SubprogramDecl& subp, const Expr& call, const ScopeSave& base);
    bool evalFileExpr(const Expr& expr, FileVal& out, FileVals& vals, FileReaders& files);
    bool evalFileStmts(const std::vector<StmtP>& stmts, FileVal& result, bool& returned,
                       bool& exited, FileVals& vals, FileReaders& files);
    bool fileAssign(const Stmt& stmt, FileVal& value, FileVals& vals, FileReaders& files);
    bool fileCall(const Stmt& stmt, FileVals& vals, FileReaders& files);
    LayeredMap<std::map<std::string, AstConst*>> m_enumConsts;  // Enumeration literals
    std::vector<std::unique_ptr<AstConst>> m_ownedConsts;  // Owns constants in the tables
    //! The tests of the process being lowered, null where no process runs
    EventTests* m_eventTestsp = nullptr;
    //! A process whose body is lowered, but not what resumes it
    struct Activation final {
        FileLine* flp = nullptr;  // Source location
        AstNodeStmt* firstp = nullptr;  // What a process with a wait runs first
        AstNodeStmt* bodyp = nullptr;  // What each later run executes, or each one without a wait
        EventTests tests;  // Signals whose events the body tests
        std::vector<AstNodeExpr*> signalps;  // Signals whose events resume it
        bool all = false;  // It is sensitive to all that it reads
        bool waits = false;  // It suspends in a wait statement, so its first run is another one
        bool concurrent = false;  // It stands for a concurrent statement
        void deleteTree();
    };
    //! Order variables by source position, then name, for stable emission
    struct AstVarLess final {
        bool operator()(const AstVar* const ap, const AstVar* const bp) const {
            const int cmp = ap->fileline()->operatorCompare(*bp->fileline());
            if (cmp != 0) return cmp < 0;
            if (ap->name() != bp->name()) return ap->name() < bp->name();
            return std::less<const AstVar*>{}(ap, bp);
        }
    };
    int m_edgeSeq = 0;  // Disambiguates the variables that hold events
    //! Set while a wait process lowers its body: a bare `wait;` reached at run time
    //! sets this flag, which gates every later activation
    AstVar* m_suspendFlagp = nullptr;
    AstVar* m_deltaTogglep = nullptr;  // Resumes the process being lowered from a zero wait
    //! Set while a process with several waits lowers: each wait becomes a timing control
    //! in place
    bool m_seqWait = false;
    //! Timing control of each wait of the process being lowered, and whether it is `for 0`
    using Waits = std::vector<std::pair<AstNode*, bool>>;
    Waits m_waits;
    //! Set what each event test under `rootp` reads at every wait; false after a diagnostic
    bool emitEventFlags(FileLine* flp, EventTests& tests, const Waits& waits, AstNode* rootp);
    bool setEventFlag(AstNodeExpr* signalp, AstVar* flagp, const std::pair<AstNode*, bool>& wait);
    bool findEventTest(AstNodeExpr* signalp, EventTest& test);
    static void resolveTest(const EventTest& test, AstNode* nodesp, AstNodeExpr* eventp,
                            AstNodeExpr* levelp);
    static bool holdsWithoutEvent(const AstNodeExpr* condp, const EventTests& tests);
    AstNodeExpr* addResumption(AstNodeExpr* condp, const Activation& activation);
    AstSenItem* takeEdge(EventTests& tests, AstNodeExpr*& condp);
    std::vector<AstNodeExpr*> bodySignals(AstNodeStmt* bodyp, const EventTests& tests);
    //! Nesting of branches that elaboration constants may keep from running, so a length
    //! mismatch in one is a run-time matter
    int m_maybeDead = 0;
    bool m_forcing = false;  // Lowering a force or a release, and its target
    // Whether a port or generic of the unit takes its index range from the actual
    bool m_actualDirection = false;
    int m_varSeq = 0;  // Disambiguates a process's own variables module-wide
    //! Active loop, with the blocks at whose end an exit or next arrives
    struct LoopFrame final {
        AstJumpBlock* exitp;  // Holds the loop
        AstJumpBlock* nextp;  // Holds the present iteration
        std::string label;  // Loop label, empty when unlabeled
    };
    std::vector<LoopFrame> m_loops;  // Active loops, innermost last
    AstJumpBlock* m_runEndp = nullptr;  // Holds what a run of the process executes
    //! Subprogram body being expanded as statements, where a return lands
    struct ReturnFrame final {
        AstVar* resultp = nullptr;  // Result variable of a function, null for a procedure
        VType type;  // Type of the result
        AstJumpBlock* endp = nullptr;  // Holds the statements of the body, a return ends it
        bool function = false;  // The body returns a value
        bool sized = false;  // The result type is the declared one
        AstVar* leftp = nullptr;  // Left bound of the result, if the declared type has none
        bool mixed = false;  // The returns have different bounds
        bool padded = false;  // They are strings of different lengths
    };
    VType typeOfReturn(const Expr& value, AstNodeExpr* valuep);
    bool noteReturn(FileLine* flp, VType type, AstNodeStmt*& stmtsp);
    void joinReturns(ReturnFrame& frame, AstNodeStmt*& stmtsp);
    AstVar* newResultVar(FileLine* flp, const std::string& name, const VType& type);
    std::vector<ReturnFrame> m_retFrames;
    int m_loopSeq = 0;  // Disambiguates internal variables
    int m_genSeq = 0;  // Disambiguates sibling generate bodies
    std::string m_genSuffix;  // Suffix for names created inside a generate
    std::set<std::string> m_cellNames;  // Names of the instances of the module
    const ModuleMap* m_modulesp = nullptr;  // Modules of the instantiated entities
    const PackageTable::Impl* m_packagesp = nullptr;  // Packages visible to this unit
    AstPackage* m_pkgp = nullptr;  // Package whose signals are being emitted
    std::map<std::string, PackageSignal> m_packageSignals;  // Signals of the package emitted
    LayeredSet<std::set<std::string>> m_imported;  // Names that came from a used package
    // Names a `use` clause or a selected name made visible; a package does not re-export
    // them (IEEE 1076-2008 12.4)
    LayeredSet<std::set<std::string>> m_useImported;
    // Package that made each imported object name visible, so a second package's
    // homograph of that name is caught (IEEE 1076-2008 12.4)
    LayeredMap<std::map<std::string, std::string>> m_objectFrom;
    // Names more than one `use` clause made visible; a reference to one is an error
    LayeredSet<std::set<std::string>> m_ambiguousObjects;
    std::map<std::string, PackageScope> m_packageScopes;  // Built by packageScope
    std::map<const EntityUnit*, ScopeSave> m_entityScopes;  // Built by entityScope
    LayeredSet<std::set<std::string>> m_ambiguousTypes;  // Type names from two packages
    LayeredSet<std::set<std::string>> m_ambiguousLiterals;  // Literals from two types
    //! Standard packages the unit's `use` clauses name, as `pkg` for `.all` or `pkg.decl`
    LayeredSet<std::set<std::string>> m_stdUses;
    //! Element structure of an array dtype, including a function result's return type
    std::map<AstNodeDType*, VType> m_arrayDtypes;
    //! Owns what VType::originp points to, such as the low bound of a formal whose actual is
    //! a slice `v(i to i + 3)`
    std::vector<AstNodeExpr*> m_origins;
    std::set<const AstVar*> m_heldOrigins;  // The temporaries among them, which do not change
    //! The enumeration type behind a dtype; its literal list is built once per dtype
    mutable std::map<AstNodeDType*, VType> m_enumDtypes;
    //! The array structure of one lowering of an expression, which its packed dtype loses
    struct LoweredType final {
        const AstNodeExpr* nodep;  // The lowered expression the type belongs to
        VType type;  // Its array structure
    };
    //! Latest lowering of each aggregate or concatenation, by the serial of the expression.
    //! An earlier one is dropped when the next starts, as its node may be gone.
    std::map<uint64_t, LoweredType> m_exprTypes;
    mutable std::set<const SubprogramDecl*> m_checkedReturns;  // Seen by checkReturns
    std::set<const AstVar*> m_variables;  // Declared variables, which are not signals
    std::set<const AstVar*> m_paddedVarps;  // Variables assigned a padded string
    LayeredMap<std::map<std::string, AliasInfo>> m_aliases;  // Aliases visible in the unit
    // Generic and port associations of an instance, where they are not the ones written: those
    // of a component in its order and with its defaults, one per element of a view port
    std::map<const Concurrent*, std::vector<PortAssoc>> m_genericAssocs;
    std::map<const Concurrent*, std::vector<PortAssoc>> m_portAssocs;
    mutable std::set<std::string> m_aliasBusy;  // Aliases being expanded (recursion guard)
    Design* const m_designp;  // Design context for generic specialization

    //! Trace a declared object, as the SystemVerilog grammar does for its variables
    static void traceDeclared(AstVar* varp) {
        varp->trace(v3Global.opt.trace() && varp->fileline()->tracingOn());
    }
    AstNodeDType* findBasic(FileLine* flp, VBasicDTypeKwd kwd) const {
        return m_rootp->typeTablep()->findBasicDType(flp, kwd);
    }
    AstNodeDType* nullArrayDType(FileLine* flp, VBasicDTypeKwd kwd, VSigning signing) const {
        AstBasicDType* const dtp
            = new AstBasicDType{flp, kwd, VSigning::UNSIGNED, VNumRange{0, 0}, 1};
        dtp->numeric(signing);
        m_rootp->typeTablep()->addTypesp(dtp);
        m_designp->nullDtypes.insert(dtp);
        return dtp;
    }
    bool isNullDType(const AstNodeDType* dtp) const { return m_designp->nullDtypes.count(dtp); }
    //! Width of a lowered value in the type of the source
    int valueWidth(const AstNodeExpr* nodep) const {
        return isNullDType(nodep->dtypep()) ? 0 : nodep->width();
    }
    //! The value of a null array
    static AstConst* makeNullArray(FileLine* flp, AstNodeDType* dtp) {
        AstConst* const constp = new AstConst{flp, V3Number{flp, 1, 0}};
        constp->dtypep(dtp);
        return signedConst(constp);
    }
    AstNodeDType* findVector(FileLine* flp, VBasicDTypeKwd kwd, VSigning signing, int left,
                             int right, bool ascending) const {
        if (ascending ? left > right : left < right) return nullArrayDType(flp, kwd, signing);
        const int width = std::abs(left - right) + 1;
        if (signing == VSigning::NOSIGN) {
            // AstBasicDType normalizes NOSIGN to UNSIGNED for a logic keyword, which would
            // make a VHDL array indistinguishable from numeric_std unsigned. Keep a
            // separate dtype instance so the frontend can tell the two apart.
            AstBasicDType* const dtp = new AstBasicDType{flp, kwd, VSigning::UNSIGNED,
                                                         VNumRange{left, right, ascending}, width};
            dtp->numeric(VSigning::NOSIGN);
            m_rootp->typeTablep()->addTypesp(dtp);
            return dtp;
        }
        return m_rootp->typeTablep()->findLogicBitDType(
            flp, kwd, VNumRange{left, right, ascending}, width, signing);
    }
    AstNodeDType* findVectorWidth(FileLine* flp, VBasicDTypeKwd kwd, VSigning signing,
                                  int width) const {
        return findVector(flp, kwd, signing, width - 1, 0, false);
    }
    VType vectorType(FileLine* flp, VBasicDTypeKwd kwd, VSigning signing, int width) const {
        VType type;
        type.kind = VType::VECTOR;
        type.width = width;
        type.kwd = kwd;
        type.signing = signing;
        type.setBounds(width - 1, 0, false);
        type.dtp = findVectorWidth(flp, kwd, signing, width);
        return type;
    }
    //! The data type of an array: its bits, and of a vector also the index range if that is static
    AstNodeDType* rangeDType(FileLine* flp, const VType& type) const {
        if (type.kind == VType::ARRAY || !type.hasStaticBounds()) {
            return findVectorWidth(flp, type.kwd, type.signing, type.width);
        }
        return findVector(flp, type.kwd, type.signing, static_cast<int>(type.staticLeft()),
                          static_cast<int>(type.staticRight()), type.ascending);
    }
    //! Element type of an array or vector; a vector's element is a scalar of its kind
    VType elementType(const VType& type, FileLine* flp) const {
        if (type.kind == VType::ARRAY && type.elemp) return *type.elemp;
        VType elem;
        elem.kind = type.kwd == VBasicDTypeKwd::BIT ? VType::BIT : VType::LOGIC;
        elem.dtp = findBasic(flp, type.kwd);
        // Named, so an element is no longer a logic value that boolean's overload would take
        elem.typeName = type.kwd == VBasicDTypeKwd::BIT ? "bit" : "std_logic";
        return elem;
    }
    VType intType(FileLine* flp) const {
        VType type;
        type.kind = VType::INT;
        type.width = 32;
        type.dtp = findBasic(flp, VBasicDTypeKwd::INT);
        type.typeName = "integer";
        return type;
    }

    //! The predefined integer types, modeled directly rather than as a declared entry in
    //! m_types, so a discrete attribute of one needs their bounds here. All three ascend
    //! from -2^31, 0 and 1 to the high bound of the 32-bit signed model of intType
    static bool isPredefinedIntegerMark(const std::string& mark) {
        return mark == "integer" || mark == "natural" || mark == "positive";
    }
    //! `time', or its subtype of the values that are not negative (IEEE 1076-2008 5.2.4.2)
    static bool isTimeMark(const std::string& mark) {
        return mark == "time" || mark == "delay_length";
    }
    bool predefinedIntegerType(FileLine* flp, const std::string& mark, VType& out) const {
        if (isTimeMark(mark)) {
            out = timeType(flp, mark);
            return true;
        }
        if (!isPredefinedIntegerMark(mark)) return false;
        out = intType(flp);
        const int64_t low = mark == "integer" ? -0x80000000LL : (mark == "natural" ? 0 : 1);
        out.setBounds(low, 0x7fffffff, true);
        out.leftValue = static_cast<double>(low);
        return true;
    }
    VType timeType(FileLine* flp, const std::string& mark = "time") const {
        // A physical value is a 64-bit count of the step unit (femtoseconds for 'time'); 64
        // bits are needed for values like 2 sec = 2e15 fs
        VType type;
        type.kind = VType::INT;
        type.width = 64;
        type.kwd = VBasicDTypeKwd::LONGINT;
        type.dtp = findBasic(flp, VBasicDTypeKwd::LONGINT);
        type.typeName = "time";
        type.leftValue
            = mark == "time" ? static_cast<double>(std::numeric_limits<int64_t>::min()) : 0;
        type.rightValue = static_cast<double>(std::numeric_limits<int64_t>::max());
        type.ascending = true;
        return type;
    }
    VType logicType(FileLine* flp) const {
        VType type;
        type.kind = VType::LOGIC;
        type.dtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
        type.typeName = "std_ulogic";
        return type;
    }
    VType typeOfDType(AstNodeDType* dtp) const {
        VType type;
        type.dtp = dtp;
        type.width = dtp->width();
        const AstBasicDType* const basicp = VN_CAST(dtp->skipRefp(), BasicDType);
        if (!basicp) {
            type.kind = VType::VECTOR;
            return type;
        }
        type.kwd = basicp->keyword();
        if (basicp->keyword() == VBasicDTypeKwd::INT
            || basicp->keyword() == VBasicDTypeKwd::LONGINT) {
            type.kind = VType::INT;
            type.typeName = "integer";
            type.universal = true;
        } else if (basicp->keyword() == VBasicDTypeKwd::DOUBLE) {
            type.kind = VType::REAL;
            type.typeName = "real";
            type.universal = true;
        } else if (basicp->isRanged()) {
            // A ranged width-1 dtype is a one-element vector, not a scalar
            type.kind = VType::VECTOR;
            type.setBounds(basicp->left(), basicp->right(), basicp->ascending());
            type.signing = basicp->isNosign()
                               ? VSigning::NOSIGN
                               : (dtp->isSigned() ? VSigning::SIGNED : VSigning::UNSIGNED);
            if (basicp->keyword() == VBasicDTypeKwd::BIT) {
                type.typeName = "bit_vector";
            } else if (type.signing == VSigning::SIGNED) {
                type.typeName = "signed";
            } else if (type.signing == VSigning::UNSIGNED) {
                type.typeName = "unsigned";
            }
        } else {
            type.kind = basicp->keyword() == VBasicDTypeKwd::BIT ? VType::BIT : VType::LOGIC;
            type.typeName = type.kind == VType::BIT ? "bit" : "std_ulogic";
        }
        if (isNullDType(dtp)) {
            type.width = 0;
            type.setBounds(-1, 0, type.ascending);
        }
        return type;
    }
    //! The enumeration type behind a dtype, with its literal order, if it has one. A dtype
    //! keeps its items, so the list is built once and its name index shared thereafter.
    bool enumTypeOfDType(AstNodeDType* dtp, VType& out) const {
        AstEnumDType* const enump = VN_CAST(dtp->skipRefToEnump(), EnumDType);
        if (!enump) return false;
        const auto cached = m_enumDtypes.find(dtp);
        if (cached != m_enumDtypes.end()) {
            out = cached->second;
            return true;
        }
        out = VType{};
        out.kind = VType::ENUM;
        out.dtp = dtp;
        out.width = dtp->width();
        std::vector<std::string> literals;
        for (AstEnumItem* itemp = enump->itemsp(); itemp;
             itemp = VN_CAST(itemp->nextp(), EnumItem)) {
            literals.push_back(itemp->name());
        }
        out.literals.assign(std::move(literals));
        m_enumDtypes[dtp] = out;
        return true;
    }
    //! Type of a lowered operand. A designator keeps the declared array structure,
    //! which a packed dtype does not carry.
    VType typeOfLowered(const Expr& expr, AstNodeExpr* nodep) const {
        UASSERT_OBJ(nodep->dtypep(), nodep, "VHDL expression has no data type");
        VType type;
        const Expr& operand = plainOperand(expr, false);
        if (typeOfDesignator(operand, type) && type.width == valueWidth(nodep)) return type;
        const auto exprIt = m_exprTypes.find(operand.serial);
        if (exprIt != m_exprTypes.end() && exprIt->second.nodep == nodep) {
            return exprIt->second.type;
        }
        // An enumeration value has the ENUM type its declared objects have
        if (enumTypeOfDType(nodep->dtypep(), type)) return type;
        const auto arrayIt = m_arrayDtypes.find(nodep->dtypep());
        if (arrayIt != m_arrayDtypes.end() && arrayIt->second.width == nodep->width()) {
            return arrayIt->second;
        }
        return typeOfDType(nodep->dtypep());
    }

    //! Whether a value of this type is an aggregate, which never folds as an integer
    static bool isAggregateType(const VType& type) {
        return type.kind == VType::ARRAY || type.kind == VType::RECORD;
    }

    //! A constructed constant takes the sign of its data type: a later reader of the
    //! number's own flag then reads a negative value back as negative, not as its pattern
    static AstConst* signedConst(AstConst* constp) {
        constp->num().isSigned(constp->dtypep()->isSigned());
        return constp;
    }
    AstConst* makeIntConst(FileLine* flp, int64_t value) const {
        const VType type = intType(flp);
        V3Number num{flp, type.width, static_cast<uint32_t>(value)};
        AstConst* const constp = new AstConst{flp, num};
        constp->dtypep(type.dtp);
        return signedConst(constp);
    }
    //! A folded constant of the type recorded for its name: an enumeration literal for an
    //! enumeration loop parameter, a 64-bit value for a time, an integer otherwise
    AstConst* makeNamedConst(FileLine* flp, const std::string& name, int64_t value) const {
        const auto typeIt = m_constTypes.find(name);
        if (typeIt == m_constTypes.end()) return makeIntConst(flp, value);
        if (!typeIt->second.isInt()) return makeEnumConst(flp, typeIt->second, value);
        // A 64-bit integer, such as a time constant, is not narrowed to 32 bits
        if (typeIt->second.width == 64) return makeTimeConst(flp, value);
        return makeIntConst(flp, value);
    }
    //! The value at a position of an enumeration type, one of the predefined ones included
    AstConst* makeEnumConst(FileLine* flp, const VType& type, int64_t value) const {
        if (type.kind == VType::LOGIC || type.kind == VType::BIT) {
            value = scalarValue(type, static_cast<int>(value));
        }
        AstConst* const constp
            = new AstConst{flp, V3Number{flp, type.width, static_cast<uint32_t>(value)}};
        constp->dtypep(type.dtp);
        return signedConst(constp);
    }
    AstConst* makeRealConst(FileLine* flp, double value) const {
        AstConst* const constp = new AstConst{flp, AstConst::RealDouble{}, value};
        constp->dtypep(findBasic(flp, VBasicDTypeKwd::DOUBLE));
        return constp;
    }
    AstConst* makeTimeConst(FileLine* flp, int64_t value) const {
        const VType type = timeType(flp);
        V3Number num{flp, type.width, static_cast<uint32_t>(value)};
        num.setQuad(static_cast<uint64_t>(value));
        AstConst* const constp = new AstConst{flp, num};
        constp->dtypep(type.dtp);
        return signedConst(constp);
    }
    //! Constant from a logic bit string; '1' sets, 'x'/'-' are don't-care, 'z' resolves low
    AstConst* makeBitsConst(FileLine* flp, AstNodeDType* dtp, const std::string& bits) const {
        if (bits.empty()) return makeNullArray(flp, dtp);
        const int width = static_cast<int>(bits.size());
        V3Number num{flp, width, 0u};
        for (int i = 0; i < width; ++i) {
            const char bit = bits[width - 1 - i];  // bits[0] is the most significant bit
            if (bit == '1') {
                num.setBit(i, '1');
            } else if (bit == 'x' || bit == '-') {
                num.setBit(i, 'x');
            } else if (bit == 'z') {
                // Keep the high-impedance value: V3Tristate lowers it for a tristate
                // driver, and any other destination resolves it to 0 (as a real 'Z' does)
                num.setBit(i, 'z');
            }
        }
        AstConst* const constp = new AstConst{flp, num};
        constp->dtypep(dtp);
        return constp;
    }
    AstConst* makeRepeatedConst(FileLine* flp, const VType& type, char bit) const {
        return makeBitsConst(flp, type.dtp, std::string(static_cast<size_t>(type.width), bit));
    }
    AstNodeExpr* makeVectorConst(FileLine* flp, const VType& type, int64_t value) const {
        if (isNullDType(type.dtp)) return makeNullArray(flp, type.dtp);
        V3Number num{flp, type.width, static_cast<uint32_t>(value)};
        AstConst* const constp = new AstConst{flp, num};
        constp->dtypep(type.dtp);
        return signedConst(constp);
    }
    //! The value an object of this type with no initializer starts at
    AstNodeExpr* makeDefaultValue(FileLine* flp, const VType& type) const;
    //! Constant from a character string: an unsigned vector of 8-bit codes with the
    //! first character in the most significant byte, matching a string generic's layout
    AstConst* makeStringConst(FileLine* flp, const std::string& text) const {
        const int length = static_cast<int>(text.size());
        const int width = 8 * length;
        AstNodeDType* const dtp
            = findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::UNSIGNED, width);
        if (text.empty()) return makeNullArray(flp, dtp);
        V3Number num{flp, width, 0u};
        for (int i = 0; i < length; ++i) {
            const unsigned char code = static_cast<unsigned char>(text[static_cast<size_t>(i)]);
            const int base = (length - 1 - i) * 8;
            for (int bit = 0; bit < 8; ++bit) {
                if ((code >> bit) & 1U) num.setBit(base + bit, '1');
            }
        }
        AstConst* const constp = new AstConst{flp, num};
        constp->dtypep(dtp);
        return constp;
    }
    AstNodeExpr* bitConst(FileLine* flp, char bit) const {
        return makeBitsConst(flp, findBasic(flp, VBasicDTypeKwd::LOGIC), std::string(1, bit));
    }
    //! Whether `use ieee.<package>.all` is in effect
    bool usesStd(const char* package) const { return m_stdUses.count(package) != 0; }
    //! A std_logic_vector that std_logic_signed makes a two's complement number
    bool isSignedLogicVector(const VType& type) const {
        return usesStd("std_logic_signed") && !usesStd("std_logic_unsigned")
               && type.isPredefinedVector() && type.kwd == VBasicDTypeKwd::LOGIC;
    }
    //! A std_logic_vector that std_logic_unsigned or numeric_std_unsigned makes an
    //! unsigned number in the arithmetic and relational operators
    bool isUnsignedLogicVector(const VType& type) const {
        return (usesStd("std_logic_unsigned") || usesStd("numeric_std_unsigned"))
               && type.isPredefinedVector() && type.kwd == VBasicDTypeKwd::LOGIC;
    }
    //! Like resizeExpr, but widening copies the sign bit whatever the operand's type
    AstNodeExpr* signExtendExpr(AstNodeExpr* exprp, const VType& to, FileLine* flp) const {
        if (exprp->width() >= to.width) return resizeExpr(exprp, to, flp);
        AstNodeExpr* const resultp = new AstExtendS{flp, exprp, to.width};
        resultp->dtypep(to.dtp);
        return resultp;
    }
    AstNodeExpr* resizeExpr(AstNodeExpr* exprp, const VType& to, FileLine* flp) const {
        if (isNullDType(to.dtp)) {
            exprp->deleteTree();
            return makeNullArray(flp, to.dtp);
        }
        AstNodeExpr* resultp = exprp;
        const int fromWidth = exprp->width();
        if (fromWidth < to.width) {
            const bool sign = exprp->dtypep()->isSigned();
            resultp = sign ? static_cast<AstNodeExpr*>(new AstExtendS{flp, exprp, to.width})
                           : static_cast<AstNodeExpr*>(new AstExtend{flp, exprp, to.width});
        } else if (fromWidth > to.width) {
            resultp = new AstSel{flp, exprp, 0, to.width};
        } else if (exprp->dtypep() && to.dtp
                   && exprp->dtypep()->isSigned() != to.dtp->isSigned()) {
            // A new dtype alone does not last: the width pass gives a reference back its
            // variable's signedness, so `signed(slv)` is marked as a signed operand
            resultp = to.dtp->isSigned() ? static_cast<AstNodeExpr*>(new AstSigned{flp, exprp})
                                         : static_cast<AstNodeExpr*>(new AstUnsigned{flp, exprp});
        }
        resultp->dtypep(to.dtp);
        return resultp;
    }

    //! numeric_std's signed resize to a narrower width: the sign bit over the low bits
    static AstNodeExpr* signedNarrow(FileLine* flp, AstNodeExpr* exprp, const VType& to) {
        AstNodeExpr* resultp = new AstSel{flp, exprp, exprp->width() - 1, 1};
        if (to.width > 1) {
            AstSel* const lowp = new AstSel{flp, exprp->cloneTree(false), 0, to.width - 1};
            resultp = new AstConcat{flp, resultp, lowp};
        }
        resultp->dtypep(to.dtp);
        AstSigned* const signedp = new AstSigned{flp, resultp};
        signedp->dtypep(to.dtp);
        return signedp;
    }
    //! Whether a numeric vector of this type can hold the value
    static bool fitsVector(int64_t value, const VType& type) {
        int bits = type.width;
        if (type.signing == VSigning::SIGNED) {
            --bits;
            if (value < 0) value = ~value;
        }
        return value >= 0 && (bits >= 63 || (value >> bits) == 0);
    }

    //! A selected element or field of a packed value: a real holds the bits of its double
    static AstNodeExpr* packedElementValue(FileLine* flp, AstNodeExpr* selp, const VType& elem) {
        if (elem.kind != VType::REAL) {
            selp->dtypep(elem.dtp);
            return selp;
        }
        return new AstBitsToRealD{flp, selp};
    }

    bool typeOfObject(const TypeSpec& spec, VType& out);
    bool isObject(const std::string& name) const;
    //! The value of a physical unit used as a name, such as the `ns` of `n * ns`
    bool unitValue(const Expr& expr, int64_t& value) const;
    bool resolveType(const TypeSpec& spec, VType& out);
    static bool constrainedTwice(const TypeSpec& spec, const VType& type);
    bool resolveTypePredefined(const TypeSpec& spec, const std::string& mark, VType& out);
    bool predefinedArrayType(FileLine* flp, const std::string& mark, VType& out) const;
    //! Whether a use clause or a qualified name makes a type of a standard package visible
    bool checkStdTypeVisible(const TypeSpec& spec, const std::string& mark);
    bool checkStdTypeVisible(const TypeSpec& spec);
    void registerType(const TypeDecl& decl);
    //! Whether nothing reads what an attribute declaration or specification declares, a name
    //! that ends in `'attribute`. It is only checked then, as its type may have no model.
    bool isUnreadAttribute(const std::string& name) const {
        const std::size_t tick = name.rfind('\'');
        return tick != std::string::npos && tick + 1 < name.size()
               && !m_designp->readAttributes.count(name.substr(tick + 1));
    }
    bool registerViewType(const TypeDecl& decl, VType& type);
    static bool notATypeView(FileLine* flp, const std::string& mark);
    static bool viewUnconstrained(const VType& obj, const ViewInfo& leaves);
    void registerEnumType(FileLine* flp, const TypeDecl& decl, VType& type);
    bool resolveArrayElement(const TypeDecl& decl, VType& elem);
    bool registerArrayType(const TypeDecl& decl, VType& type);
    bool registerRecordType(const TypeDecl& decl, VType& type);
    void emitPackage(const PackageUnit& pkg);
    //! Register a declarative part's types, deferring one whose constraint names a constant
    //! of the same part written above it that the pre-scan did not fold: the part's
    //! constants are emitted after all of its types, so only a first use can see the value
    void registerTypes(const std::vector<TypeDecl>& types, const std::vector<Decl>& decls);
    //! Register the deferred types, reporting one whose constraint still cannot resolve
    void finishDeferredTypes();
    //! Register the deferred types whose constants have values now, so a declaration that
    //! follows, such as an initializer calling a subprogram, can use them
    void registerReadyDeferredTypes(const std::vector<Decl>& decls);
    static bool exprNamesAny(const Expr& expr, const std::set<std::string>& names);
    static bool typeDeclNamesAny(const TypeDecl& decl, const std::set<std::string>& names);
    static bool typeDeclMarksAny(const TypeDecl& decl, const std::set<std::string>& names);
    //! Whether a range attribute of the type names an object the part has not declared yet
    bool typeDeclNeedsLaterObject(const TypeDecl& decl) const;
    bool exprNeedsLaterObject(const Expr& expr) const;
    //! Make a package visible; `only` names one declaration to import instead. `direct`
    //! records the import against `use` clauses, so two of them can make a name ambiguous
    void importPackage(const std::string& name, const std::string& only = "", bool direct = false);
    void importInfo(const PackageInfo& info, const std::string& name, const std::string& only,
                    bool direct);
    //! What the bodies of a package or package instance see
    const ScopeSave& packageScope(const std::string& name) const;
    const ScopeSave& entityScope(const EntityUnit& entity) const;
    //! What the body and the declaration of a visible subprogram see
    const ScopeSave& declaredScope(const SubprogramRef& ref) const;
    //! Makes the scope an alias is declared in current, for its designator; a const folder
    //! may use it too, as the tables are the same again afterwards
    class AliasScope final {
        Lowering& m_lowering;  // Lowering whose scope is switched
        const ScopeSave m_saved;  // Scope to return to
        InlineEnv* const m_inlinep;  // Bindings to return to

    public:
        AliasScope(const Lowering& lowering, const AliasInfo& alias);
        ~AliasScope();
    };
    //! True when two use clauses left this non-overloadable name not directly visible
    //! (IEEE 1076-2008 12.4); reports the error at the reference and returns true
    bool rejectAmbiguous(FileLine* flp, const std::string& folded, const std::string& spelling);
    //! A declaration hides a use-visible homograph and the ambiguity between such homographs
    //! (IEEE 1076-2008 12.4). A subprogram or literal overloads the ones already visible
    void declareName(const std::string& folded, bool overloadable = false);
    //! Remove a name from the object and type tables, leaving what it may overload
    void eraseObject(const std::string& folded);
    //! Record integer constants that a type declaration may depend on
    void preScanIntConstants(const std::vector<Decl>& decls);
    //! A constant whose value is known only at run time, such as one initialized from a
    //! subprogram's formal: the caller declares it as a variable set on entry
    struct RuntimeConst final {
        std::vector<std::pair<std::string, std::string>> names;  // Declared (folded, spelling)
        VType type;  // Resolved type
        AstNodeExpr* valuep = nullptr;  // Initial value, owned by the receiver
        FileLine* flp = nullptr;  // Source location
    };
    //! Emit a constant; a non-static value goes to `runtimeOut` when given, else is refused
    //! Integer constants of package bodies by package name, folded before any package is
    //! emitted so a type that names a deferred constant resolves before its body is read
    std::map<std::string, std::map<std::string, int64_t>> m_bodyIntConsts;
    void emitConstant(const std::vector<std::pair<std::string, std::string>>& names,
                      const TypeSpec& type, const Expr* initp, FileLine* flp, bool deferredOk,
                      std::vector<RuntimeConst>* runtimeOut = nullptr);
    //! Emit a constant declared outside a subprogram; a value known only when the declaration
    //! is elaborated becomes a variable initialized then
    void emitModuleConstant(const Decl& decl, const std::string& prefix);
    void foldInitialReads();
    //! Resolved type of a constant, with a value lowered early when the type needed it
    struct ConstantTypeInfo final {
        VType type;  // Resolved type of the constant
        bool intConstant = true;  // The constant has an integer type
        bool realConstant = false;  // The constant has type real
        AstNodeExpr* valuep = nullptr;  // A value lowered early, when the type needed it
    };
    bool deferUnresolvedConstant(const std::vector<std::pair<std::string, std::string>>& names,
                                 const TypeSpec& type, const Expr& init, FileLine* flp);
    bool resolveConstantType(const TypeSpec& type, const Expr& init, FileLine* flp,
                             ConstantTypeInfo& info);
    bool storeIntConstant(const std::vector<std::pair<std::string, std::string>>& names,
                          const TypeSpec& type, const Expr& init, FileLine* flp,
                          const VType& constType);
    bool registerGenerics(const std::vector<GenericDecl>& generics,
                          const GenericBindings* bindingsp, bool probe);
    void freeInstanceBindings();  // Releases the bindings kept for one instance's ports
    AstModule* specializeInstance(const Concurrent& conc, const EntityUnit& entity,
                                  AstModule* basep, const PortBoundsMap& portBounds);
    //! The type that gives an unconstrained port its index ranges at one instance
    bool derivePortType(const EntityUnit& entity, const Concurrent& conc, const PortDecl& port,
                        VType& out);
    //! Take each index range that `type` leaves open from `from`
    void constrainType(FileLine* flp, VType& type, const VType& from) const;
    //! Resolve a generic type association such as `std_logic_vector(3 downto 0)`
    bool resolveTypeActual(const Expr& actual, VType& out);
    bool reserveName(const std::string& folded, const std::string& spelling, FileLine* flp);
    //! The assignment of an initial value to `varp`, or null with the reason reported
    AstNodeStmt* makeInitialAssign(AstVar* varp, const VType& type, const Expr& init);
    //! Give a declared object of the module its initial value, or note that it starts at the
    //! default of its type
    void emitInitialValue(AstNodeModule* modp, AstVar* varp, const VType& type, const Expr* initp);
    //! Emit the default values noted for the module, once all its drivers are known
    void emitDefaultValues(AstNodeModule* modp);
    //! What drives an object of the module that has no initial value
    struct Drivers final {
        std::vector<bool> continuous;  // Bits a continuous assignment or an instance drives
        bool other = false;  // Something else writes the variable
        bool continuousOnly() const { return !continuous.empty() && !other; }
    };
    //! Append the assignments that give the part of `varp` at bit `offset` past the value of
    //! `basep`, when set, the default value of `type`, but for the bits driven continuously
    void addDefaults(AstNodeModule* modp, AstVar* varp, const VType& type, AstVar* basep,
                     int offset, const Drivers* driversp, AstNodeStmt*& stmtsp);
    //! A variable of the frontend's own, which gets no unused or undriven warning
    static AstVar* newInternalVar(FileLine* flp, const std::string& name, AstNodeDType* dtp);
    AstNodeDType* enumDType(FileLine* flp, const TypeDecl& decl, int width);
    bool scalarPosition(const Expr& bound, const VType& type, int& position);
    bool constrainArray(FileLine* flp, VType& type, const VType& range);
    bool applyRange(const TypeSpec& spec, VType& type);
    //! Whether an array of this length and element width stays within MAX_TYPE_WIDTH
    bool arrayWidthFits(FileLine* flp, const VType& type);
    //! Constrain a nested-array subtype `t(r1)(r2, ...)` by descending one level per
    //! constraint; a fresh copy, and any residual unconstrained level is rejected
    bool applyIndexConstraints(const TypeSpec& spec, VType& out);
    //! Apply a record subtype's per-member ranges, widening each constrained element
    bool applyMemberConstraints(const TypeSpec& spec, VType& out);
    //! Complete a record type with unconstrained members from a constant's aggregate
    bool typeOfOperand(const Expr& value, const VType* contextp, VType& type);
    void sizeAggregateType(const Expr& agg, VType& type);
    //! Deep copy of a subtype indication, for a constraint completed from a value
    static TypeSpec copySpec(const TypeSpec& spec);
    //! Constrain one record element to a fixed vector range
    void setRecordField(FileLine* flp, VField& field, const VType& range);
    //! Recompute a record's total width, MSB-first offsets and packed dtype
    void finalizeRecordFields(FileLine* flp, VType& rec) const;
    static std::vector<TypeSpec::MemberConstraint>
    copyMemberConstraints(const std::vector<TypeSpec::MemberConstraint>& members);
    bool constraintBounds(const TypeSpec& spec, VType& range, const VType* indexp = nullptr);
    static void indexTypeBounds(VType& type);
    bool indexPosition(const Expr& expr, const VType* indexp, int64_t& position);
    bool indexBounds(const ExprP& leftp, const ExprP& rightp, const VType* indexp, int64_t& left,
                     int64_t& right);
    bool discreteTypeRange(const Expr& rangeExpr, VType& range);
    AstNodeExpr* loopValue(FileLine* flp, const VBound& value, const VType* enump) const {
        return enump && !value.originp() ? makeEnumConst(flp, *enump, value.offset())
                                         : makeIndex(flp, value);
    }
    bool discreteMark(const Expr& name, VType& out) const;
    bool loopEnumType(const Expr* boundp, bool whole, VType& out) const;
    bool loopEnumType(const Stmt& loop, VType& out) const {
        return loopEnumType(loop.b.get(), !loop.c, out);
    }
    bool loopBounds(const ExprP& leftp, const ExprP& rightp, int64_t& left, int64_t& right);
    //! The index range an array attribute names: `A'HIGH(2)` is the second one, and an
    //! attribute written without an index is the first, IEEE 1076-2008 16.2.3
    const VType* indexRangeLevel(const Expr& expr, const VType& type) const;
    bool indexIn(const VType& type, const Expr& index, VBound& position) const;
    bool fixedRange(const VType& type, const Expr& left, const Expr& right, bool ascending,
                    VType& range) const;
    bool rebaseRange(const VType& type, VType& range) const;
    bool relativeRange(const Expr& left, const Expr& right, bool ascending, VType& range);
    AstNodeExpr* keepOrigin(AstNodeExpr* originp, bool hold);
    //! Two static bounds
    bool staticIndexes(const ExprP& leftp, const ExprP& rightp, int64_t& left,
                       int64_t& right) const {
        return staticInt(leftp, left) && staticInt(rightp, right);
    }
    bool staticIndexesFold(const ExprP& leftp, const ExprP& rightp, int64_t& left,
                           int64_t& right) {
        return staticIntFold(leftp, left) && staticIntFold(rightp, right);
    }
    //! The value of a bound or an index
    AstNodeExpr* makeIndex(FileLine* flp, const VBound& index) const;
    std::string subprogramsKey(const Expr& name) const;
    KnownValue valueOfBound(const VBound& bound, bool recorded) const;
    bool leavesBoundsOpen(const std::string& mark) const;
    const Expr& plainOperand(const Expr& expr, bool converted) const;
    bool takeOrigin(const Expr& actual, VType& type);
    void holdOrigins(VType& type);
    //! Type of a lowered value, with its bounds also when they are only known at run time
    VType typeOfValue(const Expr& expr, AstNodeExpr* nodep) {
        VType type = typeOfLowered(expr, nodep);
        takeOrigin(expr, type);
        return type;
    }
    //! The value of an integer, or the position of a discrete value, that elaboration fixes
    bool evalInt(const Expr& expr, int64_t& value) const;
    bool evalIntName(const Expr& expr, int64_t& value) const;
    bool evalIntAttribute(const Expr& expr, int64_t& value) const;
    bool evalAttrArgument(const Expr& expr, const VType& type, int64_t& value) const;
    bool evalIntBinary(const Expr& expr, int64_t& value) const;
    bool evalIntIndex(const Expr& expr, int64_t& value) const;
    //! Text of a string operand whose characters are fixed at elaboration
    bool stringOperandText(const Expr& expr, std::string& out) const;
    ExprP valueLiteral(const Expr& attr) const;
    //! Text of a string constant or string generic visible here
    bool stringConstText(const std::string& name, std::string& out) const;
    //! Evaluate a locally static real-valued expression
    bool evalReal(const Expr& expr, double& value) const;
    bool evalRealBound(const Expr& attr, double& value) const;
    //! A real constant visible here, with its value when `value` is given
    bool isRealConst(const std::string& name, double* value = nullptr) const;
    //! Evaluate a locally static condition: a literal, a comparison of literals, or a
    //! pure function of literals returning one. An elaboration-time check such as
    //! `assert is_power_of_two(n)` folds, so its callee's body is never lowered.
    bool evalCond(const Expr& expr, bool& value) const;
    bool mentionsReal(const Expr& expr) const;
    //! Whether an expression names a signal, port or variable, so no value folds from it
    bool readsObject(const Expr& expr) const;
    bool rejectUnmodelledObject(const VType& type, FileLine* flp, bool allowUnconstrained = false);
    bool staticInt(const ExprP& exprp, int64_t& value) const {
        return exprp && evalInt(*exprp, value);
    }
    //! Static integer value, also folding a call to a pure function
    bool staticIntFold(const ExprP& exprp, int64_t& value);
    void explainNotStatic(const Expr* exprp);
    bool foldLowered(const Expr& expr, int64_t& value);
    bool foldEvaluated(const Expr& expr, int64_t& value);
    //! Whether a delay expression is a static zero, which a cycle model already has
    bool staticZeroDelay(const ExprP& delayp) {
        int64_t value = 0;
        return delayp && staticIntFold(delayp, value) && value == 0;
    }
    AstConst* evalActual(const Expr& actual, const VType& type) const;
    AstConst* evalCall(const Expr& call, VType::Kind kind) const;
    //! Deep copy of a frontend expression, for a synthesized type constraint
    static ExprP cloneExpr(const Expr& expr) { return vhdlnative::cloneExpr(expr); }
    bool sliceWidth(const Expr& left, const Expr& right, bool ascending, int64_t& width) const;

    //! The variable a name denotes; an alias of a signal denotes its target, which is
    //! not in the scope under its own name
    AstVar* lookupVar(const Expr& nameExpr) {
        if (AstVar* const varp = visibleVar(nameExpr.text)) return varp;
        AstNodeExpr* const aliasp = lowerAlias(nameExpr, false);
        AstVarRef* const refp = VN_CAST(aliasp, VarRef);
        AstVar* const varp = refp ? refp->varp() : nullptr;
        if (aliasp) aliasp->deleteTree();
        return varp;
    }

    //! A vector mark that leaves the bounds open: the object's value fixes them
    static bool isUnconstrainedVectorMark(const TypeSpec& type) {
        if (type.hasRange || !type.constraintMark.empty()) return false;
        return type.mark == "std_logic_vector" || type.mark == "std_ulogic_vector"
               || type.mark == "bit_vector" || type.mark == "unsigned" || type.mark == "signed";
    }

    //! An unconstrained vector object whose value is a bit string: the literal fixes the
    //! width, e.g. `constant c : std_logic_vector := "0011"`
    bool isLiteralSizedVector(const TypeSpec& type, const Expr* initp) const {
        return initp && initp->kind == Expr::BITS_LIT && isUnconstrainedVectorMark(type);
    }

    //! The predefined functions that return the text of a value
    static bool isToStringFunction(const std::string& name) {
        return name == "to_string" || name == "to_binary_string" || name == "to_bstring"
               || name == "to_hex_string" || name == "to_hstring" || name == "to_octal_string"
               || name == "to_ostring";
    }
    //! Whether values of a type are strings, whose literals are characters
    static bool isCharacterArray(const VType& type) {
        return type.typeName == "string"
               || (type.kind == VType::ARRAY && type.elemp && type.elemp->typeName == "character");
    }
    //! Whether a context is an array of a declared enumeration type
    static bool isEnumArray(const VType* typep) {
        return typep && typep->kind == VType::ARRAY && typep->elemp
               && typep->elemp->kind == VType::ENUM;
    }
    //! The type of a string of a given length: 8-bit character codes indexed from 1 up
    VType stringType(FileLine* flp, int length) const {
        VType type;
        type.kind = VType::ARRAY;
        type.elemp
            = std::make_shared<VType>(vectorType(flp, VBasicDTypeKwd::LOGIC, VSigning::NOSIGN, 8));
        type.elemp->typeName = "character";
        type.elemWidth = 8;
        type.kwd = VBasicDTypeKwd::LOGIC;
        type.signing = VSigning::NOSIGN;
        type.setBounds(1, length, true);
        type.width = 8 * length;
        type.dtp = findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::NOSIGN, type.width);
        type.typeName = "string";
        type.indexLeft = VBound{1};
        return type;
    }
    //! A string whose length its value gives
    VType openStringType(FileLine* flp) const {
        VType type = stringType(flp, 0);
        type.dtp = nullptr;
        return type;
    }
    //! Signing a vector mark denotes: numeric_std unsigned/signed, or a VHDL array
    static VSigning vectorSigning(const std::string& mark) {
        if (mark == "signed" || mark == "u_signed") return VSigning::SIGNED;
        if (mark == "unsigned" || mark == "u_unsigned") return VSigning::UNSIGNED;
        return VSigning::NOSIGN;
    }
    //! The type a vector mark names, without an index range
    static VType unconstrainedVectorType(const std::string& mark) {
        VType type;
        type.kind = VType::VECTOR;
        type.kwd = mark == "bit_vector" ? VBasicDTypeKwd::BIT : VBasicDTypeKwd::LOGIC;
        type.signing = vectorSigning(mark);
        type.width = 0;
        type.typeName = mark == "u_signed" ? "signed" : (mark == "u_unsigned" ? "unsigned" : mark);
        return type;
    }
    //! The type such a value has: the mark's element type and the literal's width
    VType literalVectorType(FileLine* flp, const std::string& mark, int width) const {
        const VBasicDTypeKwd kwd
            = mark == "bit_vector" ? VBasicDTypeKwd::BIT : VBasicDTypeKwd::LOGIC;
        VType type = vectorType(flp, kwd, vectorSigning(mark), width);
        type.typeName = mark == "u_signed" ? "signed" : (mark == "u_unsigned" ? "unsigned" : mark);
        return type;
    }

    //! The type a bit string gives an unconstrained vector mark: its bounds run up from the
    //! left of the natural index subtype (IEEE 1076-2008 9.3.2)
    VType sizedLiteralType(FileLine* flp, const std::string& mark, int width) {
        VType type = literalVectorType(flp, mark, width);
        type.setBounds(0, width - 1, true);
        type.dtp = rangeDType(flp, type);
        return type;
    }

    bool isIntrinsic(const std::string& name) const {
        static const char* const names[] = {"is_x",
                                            "is_x01",
                                            "is_x01z",
                                            "is_ux01",
                                            "to_x01",
                                            "to_01",
                                            "to_x01z",
                                            "to_ux01",
                                            "std_match",
                                            "resize",
                                            "shift_left",
                                            "shift_right",
                                            "shl",
                                            "shr",
                                            "rotate_left",
                                            "rotate_right",
                                            "minimum",
                                            "maximum",
                                            "find_leftmost",
                                            "find_rightmost",
                                            "and_reduce",
                                            "or_reduce",
                                            "xor_reduce",
                                            "nand_reduce",
                                            "nor_reduce",
                                            "xnor_reduce",
                                            "conv_integer",
                                            "conv_std_logic_vector",
                                            "conv_unsigned",
                                            "ext",
                                            "sxt",
                                            "conv_signed",
                                            "to_stdlogicvector",
                                            "to_stdulogicvector",
                                            "to_slv",
                                            "to_sulv",
                                            "to_bitvector",
                                            "to_stdulogic",
                                            "to_bit"};
        for (const char* const candidate : names) {
            if (name == candidate) return true;
        }
        return false;
    }
    AstNodeExpr* lowerSameTypeOperand(const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerIntrinsic(const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerIntrinsicStdMatch(FileLine* flp, const std::vector<ExprP>& argsp);
    AstNodeExpr* lowerIntrinsicResize(FileLine* flp, const std::string& fn,
                                      const std::vector<ExprP>& argsp, const VType* contextp);
    //! Fixed-point types of ieee.fixed_pkg (V3VhdlNativeLowerFixed.cpp)
    static bool isFixedName(const std::string& name);
    bool fixedPointKnown(FileLine* flp, const VType& type);
    static bool isFixedType(const VType& type) {
        return type.kind == VType::VECTOR
               && (type.typeName == "sfixed" || type.typeName == "ufixed");
    }
    bool fixedPackageUsed() const;
    bool isFixedFunction(const std::string& name) const;
    VType fixedType(FileLine* flp, bool isSigned, int left, int right) const;
    AstNodeExpr* noteFixed(const Expr& expr, AstNodeExpr* nodep, const VType& type);
    AstNodeExpr* fixedAlign(FileLine* flp, AstNodeExpr* valuep, const VType& type, int high,
                            int low);
    AstNodeExpr* fixedSel(FileLine* flp, AstNodeExpr* fromp, int lsb, int width);
    AstNodeExpr* fixedResize(FileLine* flp, AstNodeExpr* argp, const VType& at, int left,
                             int right, bool saturate, bool round);
    struct BinaryOperands;
    AstNodeExpr* lowerFixedBinary(FileLine* flp, const Expr& expr, const std::string& op,
                                  BinaryOperands& ops);
    AstNodeExpr* lowerFixedUnary(FileLine* flp, const Expr& expr, AstNodeExpr* operandp,
                                 const VType& type);
    //! `handled` is false when the call is not a fixed-point one (numeric_std's resize)
    AstNodeExpr* lowerFixedCall(const Expr& expr, bool& handled);
    AstNodeExpr* lowerFixedRealBinary(FileLine* flp, const Expr& expr, bool& handled);
    static constexpr int FIXED_GUARD_BITS = 3;  // fixed_pkg's fixed_guard_bits
    AstNodeExpr* fixedConstFromReal(FileLine* flp, double real, const VType& type, bool saturate,
                                    bool round, int guard);
    AstNodeExpr* fixedFromRealValue(FileLine* flp, AstNodeExpr* realp, const VType& type,
                                    bool saturate, bool round, int guard);
    //! Whether an operand is a real, static or not
    bool isRealOperand(const Expr& expr) const;
    AstNodeExpr* lowerIntrinsicFind(FileLine* flp, const std::string& fn,
                                    const std::vector<ExprP>& argsp);
    AstNodeExpr* makeMinMax(FileLine* flp, AstNodeExpr* lhsp, AstNodeExpr* rhsp, bool maximum);
    AstNodeExpr* lowerArrayMinMax(const Expr& array, bool maximum);
    AstNodeExpr* lowerIntrinsicMinMax(FileLine* flp, const std::string& fn,
                                      const std::vector<ExprP>& argsp);
    //! Unary reduction `and`/`or`/`xor` and their negations
    AstNodeExpr* makeReduction(FileLine* flp, AstNodeExpr* operandp, const std::string& op);
    AstNodeExpr* lowerEdgeCall(const Expr& expr);
    //! The test of the events of a static signal name, false with a diagnostic if it is none
    bool eventTest(const Expr& name, EventTest& test);
    //! What happened to a signal, for its attributes. Each part exists once something reads it.
    struct SignalHistory final {
        std::string prefix;  // Of the names of its variables
        AstNodeExpr* signalp = nullptr;  // The signal, owned by the sensitivity of alwaysp
        AstAlways* alwaysp = nullptr;  // Updates the history on each event
        AstVar* beforep = nullptr;  // Value of the delta before, so 'delayed
        AstVar* lastp = nullptr;  // Value before the last event
        AstVar* timep = nullptr;  // Time of the last event, negative if there was none
        AstVar* countp = nullptr;  // Number of events
        std::map<int64_t, AstVar*> passedps;  // Number of the last event at least this long ago
        std::map<int64_t, AstVar*> delayedps;  // The signal, delayed by this time
    };
    std::map<std::tuple<AstVar*, int, int>, SignalHistory> m_histories;  // By variable and bits
    //! The 'transaction of a signal
    struct Transactions final {
        AstVar* togglep = nullptr;  // Its value
        FileLine* flp = nullptr;  // First use
    };
    std::map<AstVar*, Transactions, AstVarLess> m_transactions;  // By signal
    SignalHistory& historyOf(AstNodeExpr* signalp, AstVar* varp, int lsb);
    AstVar* newHistoryVar(SignalHistory& history, const std::string& name, AstNodeDType* dtp,
                          AstNodeExpr* initialp, AstNodeExpr* eventp, AstNode* delayp = nullptr);
    //! Whether an attribute of a signal is a signal itself
    static bool isSignalAttribute(const std::string& name) {
        return name == "delayed" || name == "quiet" || name == "stable" || name == "transaction";
    }
    static bool isHistoryAttribute(const std::string& name);
    AstNodeExpr* lowerHistoryAttr(const Expr& expr);
    void emitTransactions();
    //! Whether a signal differs from its earlier value
    AstNodeExpr* makeChanged(FileLine* flp, AstNodeExpr* nowp, AstNodeExpr* beforep) const {
        AstNodeExpr* const changedp
            = nowp->dtypep()->isDouble()
                  ? static_cast<AstNodeExpr*>(new AstNeqD{flp, nowp, beforep})
                  : new AstNeq{flp, nowp, beforep};
        changedp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
        return changedp;
    }
    AstNodeExpr* makeRotate(FileLine* flp, AstNodeExpr* valuep, AstNodeExpr* amountp, bool left);
    //! The shifted value for one direction, consuming its operands. `op` is one of
    //! sll/srl/sla/sra, already normalized to the direction the count names
    AstNodeExpr* makeShift(FileLine* flp, AstNodeExpr* valuep, AstNodeExpr* amountp,
                           const std::string& op, const VType& vt);
    AstNodeExpr* makeMod(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp, AstNodeDType* dtp,
                         bool sign);
    AstNodeExpr* makeRem(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp, AstNodeDType* dtp,
                         bool sign);
    bool isConversion(const std::string& name) const {
        return name == "std_logic_vector" || name == "std_ulogic_vector" || name == "bit_vector"
               || name == "unsigned" || name == "signed" || name == "u_unsigned"
               || name == "u_signed" || name == "to_integer" || name == "to_unsigned"
               || name == "to_signed" || name == "integer" || name == "natural"
               || name == "positive" || isTimeMark(name);
    }

    bool isPaddedString(const AstNodeExpr* valuep) const;
    AstAssign* newVariableAssign(FileLine* flp, AstNodeExpr* lhsp, AstNodeExpr* rhsp);
    AstNodeExpr* lowerExpr(const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerExprKind(const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerCharLiteral(FileLine* flp, const Expr& expr, const VType* contextp);
    AstNodeExpr* makeNow(FileLine* flp);
    static bool checkLiteralElements(FileLine* flp, const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerBitStringLiteral(FileLine* flp, const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerEnumArrayLiteral(FileLine* flp, const Expr& expr, VType type);
    //! Report a name that nothing visible declares
    AstNodeExpr* unknownName(const Expr& expr) const;
    AstNodeExpr* lowerName(FileLine* flp, const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerQualification(FileLine* flp, const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerUnary(FileLine* flp, const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerIndexedCall(FileLine* flp, const Expr& expr, const VType* contextp);
    ExprP indexOfNoFormalCall(const Expr& expr) const;
    AstNodeExpr* lowerToString(FileLine* flp, const Expr& expr, const std::string& name);
    AstNodeExpr* lowerRealElement(const Expr& expr, const VType& type);
    AstNodeExpr* lowerRealPartsEqual(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp,
                                     const VType& type);
    AstNodeExpr* lowerOthersAssociation(FileLine* flp, const Expr& expr, const VType* contextp);
    //! Lowered operands of a binary expression with their resolved VHDL types
    struct BinaryOperands final {
        AstNodeExpr* lp = nullptr;  // Lowered left operand
        AstNodeExpr* rp = nullptr;  // Lowered right operand
        VType lt;  // Resolved type of the left operand
        VType rt;  // Resolved type of the right operand
    };
    //! Rejects a static integer result that overflows a 32-bit integer
    bool binaryStaticFits(FileLine* flp, const Expr& expr);
    AstNodeExpr* foldRealRelation(FileLine* flp, const Expr& expr, const std::string& op);
    bool isCharacterArrayOperand(const Expr& other);
    AstNodeExpr* lowerIntExpr(const Expr& expr);
    AstNodeExpr* lowerTypedOperand(const Expr& expr, const VType* contextp);
    bool lowerBinaryOperands(const Expr& expr, const std::string& op, bool logicalOp,
                             const VType* contextp, BinaryOperands& ops);
    AstNodeExpr* lowerMatchingRelation(FileLine* flp, const Expr& expr, const std::string& op,
                                       BinaryOperands& ops);
    void reconcileRelationOperands(FileLine* flp, const Expr& expr, BinaryOperands& ops);
    void typeLiteralOperand(FileLine* flp, const Expr& side, AstNodeExpr*& operandp, VType& opType,
                            const VType& otherType, const VType* contextp);
    void reSignBitStringLiteral(FileLine* flp, const Expr& side, AstNodeExpr*& operandp,
                                VType& opType, const VType& modelType);
    AstNodeExpr* lowerRelation(FileLine* flp, const Expr& expr, const std::string& cmpOp,
                               BinaryOperands& ops, AstNodeDType* bitDtp);
    AstNodeExpr* lowerConcat(FileLine* flp, const Expr& expr, BinaryOperands& ops);
    AstNodeExpr* lowerLogicalBinary(FileLine* flp, const std::string& op, BinaryOperands& ops);
    AstNodeExpr* lowerShiftBinary(FileLine* flp, const Expr& expr, const std::string& op,
                                  BinaryOperands& ops);
    AstNodeExpr* lowerPowerBinary(FileLine* flp, const Expr& expr, BinaryOperands& ops);
    AstNodeExpr* lowerIntArithmetic(FileLine* flp, const Expr& expr, const std::string& op,
                                    BinaryOperands& ops);
    AstNodeExpr* narrowSignedQuotient(FileLine* flp, AstDivS* quotp, bool intOnLeft,
                                      const VType& to);
    AstNodeExpr* lowerVectorArithmetic(FileLine* flp, const Expr& expr, const std::string& op,
                                       BinaryOperands& ops);
    AstNodeExpr* lowerBinary(const Expr& expr, const VType* contextp);
    bool callsAny(const Expr& expr, SubprogramDecl::Behaviour least) const;
    //! Whether an expression has a call that may give another value later, or have an effect
    bool callsImpure(const Expr& expr) const { return callsAny(expr, SubprogramDecl::VARIES); }
    //! What a call has to do at least to run even if nobody uses its value. What an evaluated body
    //! prints only matters if that keeps the evaluation from working.
    SubprogramDecl::Behaviour leastToRun() const {
        return m_evaluating && !m_evalReports ? SubprogramDecl::VARIES : SubprogramDecl::REPORTS;
    }
    //! Whether an expression has such a call
    bool hasToRun(const Expr& expr) const { return callsAny(expr, leastToRun()); }
    static std::vector<const Expr*> expressionsOf(const Stmt& stmt);
    void noteSkipped(const Expr& expr);
    void noteCall(const Expr& call, const SubprogramRef& ref);
    void noteSilent(const Expr& call);
    //! Value of a condition that is static, whose calls are then not lowered
    bool foldCond(const Expr& expr, bool& value) {
        if (!evalCond(expr, value)) return false;
        noteSkipped(expr);
        return true;
    }
    AstNodeExpr* sharedValue(const Expr& expr);
    AstNodeExpr* shareValue(const Expr& expr, AstNodeExpr* valuep);
    bool shareSelector(const Stmt& stmt);
    void shareIndexes(Expr& target) const;
    //! Whether the parts of an expression have to be evaluated in order. This does not depend on
    //! where the body runs, or how.
    Order orderOf(const Expr& expr) const {
        const bool ordered = m_inProcess || !m_inlineFrames.empty();
        return ordered && callsImpure(expr) ? Order::FIXED : Order::FREE;
    }
    //! Decide it for `expr`, unless that is a part of what it was decided for
    void decideOrder(const Expr& expr) {
        if (m_order == Order::UNKNOWN) m_order = orderOf(expr);
    }
    //! Whether evaluating a part of the expression being lowered may change a variable
    bool hasEffects(const Expr& part) const {
        UASSERT_OBJ(m_order != Order::UNKNOWN, part.flp, "Nobody decided the order of the calls");
        return m_order == Order::FIXED && callsImpure(part);
    }
    //! Whether an operator does without its right operand if the left one gives the result
    enum class Skips : uint8_t { NEVER, DECIDED, UNKNOWN };
    bool mayBeUserOperator(const Expr& expr, const VType* contextp, const VType& type) const;
    Skips skipsOperand(const Expr& expr, const VType* contextp, VType& type) const;
    AstNodeExpr* lowerShortCircuit(const Expr& expr, const VType& type);
    //! Lexicographic ordering of two VHDL arrays; consumes the operands
    AstNodeExpr* lowerArrayRelation(FileLine* flp, const std::string& cmpOp, const VType& lt,
                                    const VType& rt, AstNodeExpr*& lp, AstNodeExpr*& rp,
                                    AstNodeDType* bitDtp);
    AstNodeExpr* lowerConversion(const Expr& expr, const VType* contextp);
    //! `real(x)`: an integer converted to a double, or a real itself
    AstNodeExpr* lowerRealConversion(const Expr& expr);
    AstNodeExpr* convertNumber(FileLine* flp, AstNodeExpr* valuep, VType::Kind kind) const;
    //! A call of an ieee.math_real function on doubles, from isMathRealFunction
    AstNodeExpr* lowerMathCall(const Expr& expr);
    //! An operator with a real operand, on doubles
    AstNodeExpr* lowerRealBinary(FileLine* flp, const std::string& op, BinaryOperands& ops);
    AstNodeExpr* lowerDesignator(const Expr& expr, bool write);
    AstNodeExpr* lowerSel(const Expr& expr, AstNodeExpr* basep, const VType& baseType);
    AstNodeExpr* lowerRangeAttrSlice(FileLine* flp, const Expr& rangeExpr, AstNodeExpr* basep,
                                     const VType& baseType);
    AstNodeExpr* lowerIndexChain(const Expr& expr, AstNodeExpr* basep, const VType& baseType);
    AstNodeExpr* lowerDynamicSlice(const Expr& expr, AstNodeExpr* basep, const VType& baseType);
    bool sliceRange(const Expr& expr, const VType& baseType, VType& range);
    bool hasOwnDirection(const Expr& object) const;
    AstNodeExpr* sliceOf(FileLine* flp, AstNodeExpr* basep, const VType& baseType,
                         const VType& range);

    AstNodeStmt* lowerCase(const Stmt& stmt);
    //! The static bounds a choice stands for when it is a range or a subtype name
    bool choiceRangeBounds(const Expr& choice, int64_t& low, int64_t& high);
    //! A case over integer choices, some of them ranges too wide to expand, lowered as
    //! comparisons. Takes the selector.
    AstNodeStmt* lowerCaseRanges(const Stmt& stmt, AstNodeExpr* selectorp, const VType& selType);
    //! Build an AstCase; a case over an enumeration is exhaustive
    AstCase* makeCase(FileLine* flp, AstNodeExpr* selectorp, AstCaseItem* itemsp) const {
        AstCase* const casep = new AstCase{flp, VCaseType::CT_CASE, selectorp, itemsp};
        if (VN_CAST(selectorp->dtypep()->skipRefToEnump(), EnumDType)) casep->uniquePragma(true);
        return casep;
    }
    void lowerWaitProcess(const Process& process);
    //! Trigger of a wait for any change of a signal. That of a bit is either edge, which a
    //! constant does not have, while ET_CHANGED of a constant fires at the start.
    static AstSenItem* newChangeItem(FileLine* flp, AstNodeExpr* signalp) {
        return new AstSenItem{
            flp, signalp->width() == 1 ? VEdgeType::ET_BOTHEDGE : VEdgeType::ET_CHANGED, signalp};
    }
    //! State shared by the helpers lowering a process that suspends on a wait
    struct WaitProcessLowering final {
        const Process* processp = nullptr;  // Process being lowered
        FileLine* flp = nullptr;  // Source location of the process
        std::size_t waitIndex = 0;  // Index of the wait statement, or the body size when none
        std::size_t stopIndex = 0;  // Index of the trailing bare wait, or the body size
        const Stmt* waitp = nullptr;  // The process's wait statement
        bool singleShot = false;  // A trailing bare wait: never resumes after the first run
    };
    const Stmt* findProcessWait(const Process& process, std::size_t& waitIndex) const;
    void lowerWaitActivation(const WaitProcessLowering& ctx);
    bool findTrailingWait(const Process& process, WaitProcessLowering& ctx) const;
    AstVar* newFlag(FileLine* flp, const std::string& name);
    void lowerTimedWaitProcess(const WaitProcessLowering& ctx);
    AstSenItem* makeWaitSensitivity(const Expr& waitValue);
    void addWaitSignals(const Expr& expr, std::vector<AstNodeExpr*>& signalps);
    AstSenItem* makeSensitivityItem(const Expr& name);
    //! The variable a name denotes: a formal of an inlined subprogram bound to one, or a
    //! name in scope
    AstVar* visibleVar(const std::string& name) const;
    //! Whether a name is an alias of a part of an object, not of a whole one
    bool isPartAlias(const std::string& name);
    //! A read of the signal, or of the part of one, that a name in a sensitivity list denotes
    AstNodeExpr* lowerSignalName(FileLine* flp, const std::string& name);
    bool needsSequentialWaits(const Process& process);
    //! What a statement list does over time, in the procedures it calls too
    struct TimedStmts final {
        std::set<const SubprogramDecl*> seen;  // Stops at a recursive procedure
        int calls = 0;  // Nesting of the calls being followed
        std::set<std::string> loopVars;  // Parameters of the loops, whose values are not known
        std::size_t waits = 0;  // Waits that are not a bare `wait;`
        bool bareWait = false;  // A bare `wait;`
        bool delays = false;  // A signal assignment with a delay
    };
    void findTimedStmts(const std::vector<StmtP>& stmts, TimedStmts& found) const;
    bool isDelayed(const DelayClause& delays, const TimedStmts* foundp = nullptr) const;
    AstNodeStmt* lowerNullAssign(const Stmt& stmt);
    AstNodeStmt* lowerDelayedAssign(const Stmt& stmt);
    AstNodeStmt* lowerDrivers(AstNode* processp);
    struct DelayedDriver;
    AstNodeStmt* lowerDriver(AstVar* varp, DelayedDriver& driver);
    AstNodeStmt* joinScalars(AstVar* varp, const VType& type, AstNodeExpr* lsbp);
    void addTargetSignals(const Expr& target, std::vector<AstNodeExpr*>& signalps);
    AstDelay* makeDelay(FileLine* flp, AstNodeExpr* countp);
    void checkDelay(const AstNodeExpr* countp, const char* clause);
    AstVar* newProcessVar(FileLine* flp, const std::string& name, AstNodeDType* dtp);
    //! Record a variable that every process of a scope may use
    void addSharedVariable(AstVar* varp) {
        m_variables.insert(varp);
        m_designp->sharedVariables.insert(varp);
    }
    void lowerSequentialWaitProcess(const Process& process);
    AstNodeStmt* lowerSequentialWait(const Stmt& stmt);
    ScopeSave saveScope();
    void restoreScope(const ScopeSave& saved);
    //! Restores the enclosing declaration scope on every exit path
    class ScopeGuard final {
        Lowering& m_lowering;  // Lowering whose scope tables are restored
        const ScopeSave m_saved;  // Scope tables captured on construction

    public:
        explicit ScopeGuard(Lowering& lowering)
            : m_lowering{lowering}
            , m_saved{lowering.saveScope()} {}
        ~ScopeGuard() { m_lowering.restoreScope(m_saved); }
    };
    //! A nested declarative part: its declarations last until the end of the guard
    class LocalPart final {
        Lowering& m_lowering;  // Lowering whose part this is
        const ScopeGuard m_guard;  // Hides the part's declarations again

    public:
        explicit LocalPart(Lowering& lowering)
            : m_lowering{lowering}
            , m_guard{lowering} {
            m_lowering.m_localParts.emplace_back();
        }
        ~LocalPart() { m_lowering.m_localParts.pop_back(); }
        //! Where the part is in m_localParts, for the subprograms it declares
        int index() const { return static_cast<int>(m_lowering.m_localParts.size()) - 1; }
        //! The part's subprograms see what it has declared so far (IEEE 1076-2008 12.2)
        void declared() { m_lowering.m_localParts.back() = m_lowering.saveScope(); }
    };
    void emitProcessDecls(LocalPart& part, const Process& process);
    bool loopRange(const Stmt& stmt, VType& range);
    AstNodeStmt* lowerFor(const Stmt& stmt);
    AstNodeStmt* lowerForRuntime(const Stmt& stmt, bool up, AstNodeExpr* initp,
                                 AstNodeExpr* boundp);
    AstNodeStmt* lowerForUnrolled(const Stmt& stmt, const VType& range);
    static bool dependsOn(const Expr& expr, const std::set<std::string>& names);
    bool needsStatic(const Expr& expr, const std::set<std::string>& names, bool inReport,
                     std::set<const SubprogramDecl*>& seen) const;
    bool needsStatic(const SubprogramDecl& decl, std::set<const SubprogramDecl*>& seen) const;
    bool needsStatic(const std::vector<StmtP>& stmts, std::set<std::string>& names,
                     bool inFunction, std::set<const SubprogramDecl*>& seen) const;
    bool suspendsAtRunTime(const Stmt& stmt) const;
    //! Append the format text of one part of a report message; false when the part has
    //! no modelled text, with `failp` set to where the refusal points
    bool appendReportText(const Expr& expr, std::string& fmt, AstNodeExpr*& argsp,
                          FileLine*& failp);
    bool isPredefinedConcat(const Expr& expr) const;
    bool isToStringCall(const Expr& expr) const;
    bool realTextFormat(const Expr& expr, std::string& format, int64_t& unit);
    bool staticRealText(const Expr& expr, std::string& text);
    bool appendRealText(const Expr& expr, std::string& fmt, AstNodeExpr*& argsp);
    //! Append the text of a message part fixed at elaboration; false when the part is
    //! not a string, and reported when it is one the frontend cannot print
    bool appendStaticReportText(const Expr& expr, std::string& fmt);
    //! The text of a name fixed at elaboration: a string constant or generic, or a
    //! character constant
    bool staticReportNameText(const std::string& name, std::string& text) const;
    AstDisplay* reportDisplay(FileLine* flp, VDisplayType type, const Expr* messagep,
                              const char* fallback);
    //! The display type a report or an assert of this severity prints with
    static VDisplayType severityDisplayType(Stmt::Severity severity);
    //! The predefined type `severity_level`
    VType severityType(FileLine* flp) const;
    AstNodeStmt* reportBody(FileLine* flp, Stmt::Severity severity, const Expr* severityExprp,
                            const Expr* messagep, const char* fallback);
    AstNodeStmt* lowerReport(const Stmt& stmt);
    //! std.textio (V3VhdlNativeLowerTextio.cpp)
    static bool isTextioProcedure(const std::string& name);
    AstVar* textioVar(FileLine* flp, const char* role, AstNodeDType* dtp);
    AstVar* textioObject(const Expr& expr, VType::Kind kind, FileLine* flp);
    bool isBooleanValue(const Expr& expr);
    bool appendWriteValue(const Expr& expr, std::string& fmt, AstNodeExpr*& argsp, int field,
                          bool left, const VType* contextp = nullptr);
    AstNodeExpr* timeText(FileLine* flp, AstNodeExpr* valuep, int64_t unit,
                          const std::string& unitName);
    AstNodeExpr* lowerTimeWrite(const Expr& call);
    AstNodeStmt* lowerTextioCall(const Stmt& stmt, const std::string& name);
    AstNodeStmt* lowerFileWrite(const Stmt& stmt, const Expr& call);
    AstNodeStmt* lowerTextWrite(const Stmt& stmt, const Expr& call, const std::string& conversion);
    AstNodeStmt* lowerWriteline(const Stmt& stmt, const Expr& call, bool tee);
    AstNodeStmt* lowerDeallocate(const Stmt& stmt, const Expr& call);
    AstNodeStmt* makeClearLine(FileLine* flp, AstVar* linep);
    AstNodeStmt* lowerReadline(const Stmt& stmt, const Expr& call);
    AstNodeStmt* lowerTextRead(const Stmt& stmt, const Expr& call, bool hex);
    AstNodeStmt* lowerFileOpenClose(const Stmt& stmt, const Expr& call, bool open);
    AstNodeStmt* makeFileOpen(FileLine* flp, AstVar* filevarp, const Expr& nameExpr,
                              const std::string& modeName);
    AstNodeExpr* lowerEndfile(const Expr& expr);
    //! A failing assertion reports, and `severity failure` ends the run
    AstNodeStmt* lowerAssert(const Stmt& stmt);
    AstNodeStmt* assertBody(FileLine* flp, const Expr& condition, const Expr* messagep,
                            Stmt::Severity severity, const Expr* severityExprp);
    AstNodeStmt* makeDeltaWait(FileLine* flp);
    AstNodeStmt* lowerDelay(const Expr& expr, FileLine* flp, bool zeroIsDelta = false);
    static void collectExprNames(const Expr& expr, std::set<std::string>& names);
    //! Whether an expression has the value of a signal or variable, so constants do not fix it
    bool namesObject(const Expr& expr) const;
    static std::vector<const Expr*>
    conditionsOf(const std::vector<std::pair<ExprP, ExprP>>& alternatives);
    bool maybeFixed(const Expr& cond, bool value) const;
    std::vector<bool> maybeDead(const std::vector<const Expr*>& conditions) const;
    static bool usesBareWait(const std::vector<StmtP>& stmts);
    static bool usesSeverityFailure(const std::vector<StmtP>& stmts);
    AstNodeStmt* lowerWhile(const Stmt& stmt);
    LoopFrame* findLoop(const std::string& label);
    AstNodeStmt* lowerExit(const Stmt& stmt);
    AstNodeStmt* endRun(FileLine* flp) const;
    static bool alwaysJumps(const AstNode* stmtsp);
    static void nestBranches(const AstJumpBlock* blockp, AstNode* stmtsp, int depth);
    static AstNodeStmt* closeBlock(AstJumpBlock* blockp, AstNodeStmt* stmtsp);
    AstNodeExpr* lowerCond(const Expr& expr);
    AstNodeExpr* lowerMatching(const Expr& expr, AstNodeExpr* lp, AstNodeExpr* rp);
    //! Type information resolved for an attribute prefix
    struct AttrTypeInfo final {
        VType resolved;  // Type of the prefix when it names an object
        VType predefined;  // Predefined type when the prefix names one, e.g. integer
        const VType* typep = nullptr;  // Type the attribute applies to, null when unknown
        bool typeMark = false;  // The prefix names a type, not an object
    };
    bool isFunctionCall(const Expr& expr) const;
    bool typeOfCall(const Expr& call, VType& out);
    bool typeOfNamedCall(const Expr& prefix, VType& out) const;
    bool resolveAttrDesignator(FileLine* flp, const Expr& prefix, AttrTypeInfo& info);
    void resolveAttrNameType(FileLine* flp, const Expr& prefix, AttrTypeInfo& info);
    AstNodeExpr* lowerEventAttr(const Expr& expr);
    AstNodeExpr* lowerLogicMarkAttr(FileLine* flp, const Expr& expr, const std::string& attribute,
                                    const VType& type);
    AstNodeExpr* lowerCharacterAttr(FileLine* flp, const Expr& expr, const std::string& attribute,
                                    const VType& type);
    AstNodeExpr* lowerEnumImage(const Expr& expr, const VType& type);
    AstNodeExpr* lowerEnumAttr(FileLine* flp, const Expr& expr, const std::string& attribute,
                               const VType& type);
    AstNodeExpr* lowerAttrWithArgs(FileLine* flp, const Expr& expr, const std::string& attribute,
                                   const VType& type);
    AstNodeExpr* lowerRangeAttr(FileLine* flp, const std::string& attribute, const VType& type);
    AstNodeExpr* lowerAttr(const Expr& expr);
    static bool isDrivingValue(const Expr& expr) {
        return expr.kind == Expr::ATTR && expr.text == "driving_value";
    }
    AstNodeExpr* lowerDrivingValue(const Expr& expr);
    AstNodeExpr* lowerPathName(const Expr& expr);
    //! One run of elements covered by one associated value
    struct AggregateSegment final {
        int offset = 0;  // Bit offset of the segment
        int width = 1;  // Bit width of the segment
        const Expr* exprp = nullptr;  // Value covering the segment
    };
    bool packedBitAggregateApplies(const Expr& expr, const VType& type);
    AstNodeExpr* lowerPackedBitAggregate(FileLine* flp, const Expr& expr, const VType& type);
    bool collectRecordAggregateSegments(FileLine* flp, const Expr& expr, const VType& type,
                                        std::vector<AggregateSegment>& segments,
                                        const Expr*& othersValuep);
    bool collectArrayAggregateSegments(FileLine* flp, const Expr& expr, const VType& type,
                                       std::vector<AggregateSegment>& segments,
                                       const Expr*& othersValuep);
    void fillAggregateOthers(const VType& type, std::vector<AggregateSegment>& segments,
                             const Expr* othersValuep);
    bool verifyAggregateCoverage(FileLine* flp, const VType& type,
                                 std::vector<AggregateSegment>& segments);
    AstNodeExpr* lowerAggregateSegment(FileLine* flp, const VType& type,
                                       const AggregateSegment& segment);
    AstNodeExpr* assembleAggregate(FileLine* flp, const VType& type,
                                   const std::vector<AggregateSegment>& segments);
    AstNodeExpr* lowerAggregate(const Expr& expr, const VType& type);
    AstNodeExpr* lowerAggregateValue(const Expr& expr, const VType& type);
    //! Replicate an element value `count` times, folding a constant and chunking a
    //! run-time replication to stay below the Verilator replication limit
    AstNodeExpr* repeatValue(FileLine* flp, AstNodeExpr* valuep, int count, AstNodeDType* dtp);
    bool deriveAggregateType(const Expr& expr, VType& out);
    AstNodeExpr* lowerSelectedExpr(const Expr& expr);
    const VType* typeOfName(const Expr& expr) const;
    const VType* discreteRangeType(const Expr& expr) const;
    AstNodeExpr* elementOffset(FileLine* flp, AstNodeExpr* indexp, const VType& arrayType);
    bool dynamicSliceType(const Expr& slice, const VType& baseType, VType& out) const;
    const Expr& indexedPrefix(const Expr& expr) const;
    bool lowerSkippedBounds(const Expr& outer, const Expr& prefix);
    bool typeOfDesignator(const Expr& expr, VType& out) const;
    bool isCallPrefix(const Expr& prefix) const;
    bool isPartOfCall(const Expr& expr) const;
    bool prefixHasEffect(const Expr& prefix) const;
    bool typeOfPrefix(const Expr& prefix, VType& out) const;
    bool packageNameOf(const Expr& prefix, std::string& name) const;
    bool namesPackageFunction(const Expr& expr) const;
    AstNodeExpr* lowerAlias(const Expr& nameExpr, bool write);
    void registerAlias(const AliasDecl& alias);
    void registerSubprogramAlias(const AliasDecl& alias);
    const SubprogramDecl* aliasOfPredefined(const AliasDecl& alias);
    AstNodeExpr* lowerPackageMember(const Expr& expr, const std::string& pkgName);
    VType typeOfTarget(const Expr& target, AstNodeExpr* lhsp) const;
    AstNodeExpr* lowerAlternatives(const Concurrent& conc, const VType& type);
    AstNodeStmt* lowerSelected(const Concurrent& conc);
    //! Lowered pieces of a selected assignment, shared by its conditional and case forms
    struct SelectedLowering final {
        FileLine* flp = nullptr;  // Source location
        const Concurrent* concp = nullptr;  // The selected assignment
        VType targetType;  // Resolved type of the target
        VType selectorType;  // Resolved type of the selector
        AstNodeDType* selDtp = nullptr;  // Data type of the selector
        AstNodeExpr* selectorp = nullptr;  // Lowered selector expression
        AstNodeExpr* lhsp = nullptr;  // Lowered target
        std::vector<AstNodeExpr*> values;  // Lowered value of each alternative
        bool tristate = false;  // A value is high-impedance, so the assignment is tristate
        bool allSpelled = false;  // See ChoiceCover

        void deleteValues(std::size_t from) const {
            for (std::size_t i = from; i < values.size(); ++i) {
                if (values[i]) values[i]->deleteTree();
            }
        }
    };
    bool lowerSelectedValues(SelectedLowering& ctx);
    AstNodeStmt* lowerSelectedTristate(SelectedLowering& ctx);
    AstNodeStmt* lowerSelectedCase(SelectedLowering& ctx);
    void emitConcurrent(const Concurrent& conc);
    void emitGenerateFor(const Concurrent& stmt);
    void emitLocalDecls(LocalPart& part, const LocalDecls& items, const char* prefix,
                        std::set<std::string> declared = {});
    //! Make visible what the use clauses of a nested declarative part name
    void importUses(const std::vector<UseClause>& uses) {
        for (const UseClause& use : uses) importPackage(use.pkg, use.decl, true);
    }
    //! Values of a block's generic actuals, evaluated in the enclosing scope
    bool bindBlockGenericActuals(const Concurrent& conc, std::map<std::string, int64_t>& values);
    //! A name declared in a block hides the outer name it shares, in every table
    void hideOuterName(const std::string& folded);
    //! The names a nested declarative part declares hide outer ones when they are declared
    //! (IEEE 1076-2008 12.3). A second declaration in one part stays a duplicate, for which
    //! `declared` holds the names the part has declared so far
    void hideOuterNames(const Decl& decl, std::set<std::string>& declared);
    void emitLocalTypes(LocalPart& part, const std::vector<Decl>& decls,
                        const std::vector<TypeDecl>& types,
                        const std::vector<SubprogramDecl>& subprograms,
                        std::set<std::string>& declared);
    //! Declare a block's generics in its scope, taking unassociated ones from their defaults
    bool declareBlockGenerics(const Concurrent& conc,
                              const std::map<std::string, int64_t>& values);
    //! Check a block port's index range against its actual, which the port then is
    bool matchBlockPortRange(const PortDecl& port, const std::string& spelling,
                             const VType& actual);
    //! Resolve a block's port map to the actual signals, then name them in the block's scope
    bool bindBlockPorts(const Concurrent& conc);
    //! Integer choice ranges too wide to expand to one constant per value, as (low, high)
    using WideRanges = std::vector<std::pair<int64_t, int64_t>>;
    //! The values the choices so far cover: expanded values and the wide ranges
    struct ChoiceCover final {
        std::set<int64_t> values;
        std::set<std::string> longValues;  // Values of more than 32 bits
        WideRanges wide;
        bool allSpelled = false;  // Every value of a std_logic selector is written
        std::pair<std::set<int64_t>::iterator, bool> insert(int64_t value) {
            return values.insert(value);
        }
        std::size_t count(int64_t value) const { return values.count(value); }
        std::size_t size() const { return values.size(); }
    };
    //! The constants of a choice list. Ranges wider than can be expanded go to `wideOut`
    //! when it is given, and are refused otherwise.
    bool lowerChoiceConsts(const std::vector<ExprP>& choices, const AstNodeExpr* selectorp,
                           const VType& selType, std::vector<AstConst*>& cops,
                           WideRanges* wideOut = nullptr, bool highZ = false);
    //! Find the choices of a std_logic case that the two-state model can never select
    //! (m_deadChoices), over all of its choice lists
    bool classifyChoices(const std::vector<const std::vector<ExprP>*>& arms,
                         AstNodeExpr* selectorp, const VType& selType, ChoiceCover& covered);
    template <typename T_Arms>
    bool classifyArms(const T_Arms& items, AstNodeExpr* selectorp, const VType& selType,
                      ChoiceCover& covered) {
        std::vector<const std::vector<ExprP>*> arms;
        for (const auto& item : items) arms.push_back(&item.first);
        return classifyChoices(arms, selectorp, selType, covered);
    }
    //! A case alternative none of whose choices can be selected
    bool deadArm(const std::vector<ExprP>& choices) const;
    std::set<uint64_t> m_deadChoices;  // By serial
    VType selectorType(const Expr& selector, AstNodeDType* dtp);
    //! Whether a choice list holds a range wider than can be expanded
    bool choiceListWide(const std::vector<ExprP>& choices);
    //! The condition that the selector is one of the constants or inside a wide range. The
    //! constants are consumed; null when the choice list is empty (the `others` arm).
    AstNodeExpr* choiceCond(FileLine* flp, const AstNodeExpr* selectorp,
                            std::vector<AstConst*>& cops, const WideRanges& wide);
    //! Whether a constant selector value is inside one of the ranges
    static bool wideContains(const WideRanges& wide, const AstConst* valuep);
    //! Add the values one choice list covers; a value already there is a duplicate
    //! or overlapping choice (IEEE 1076-2008 10.9)
    static bool addChoiceValues(const std::vector<AstConst*>& cops, ChoiceCover& covered,
                                const char* what);
    //! Add the wide ranges of one choice list, which must not overlap anything covered
    static bool addWideChoices(FileLine* flp, const WideRanges& wide, ChoiceCover& covered,
                               const char* what);
    //! Whether the choices cover every value the selector can take; a selector too
    //! wide to enumerate needs an `others` arm (IEEE 1076-2008 10.9)
    bool choicesComplete(AstNodeDType* selDtp, const VType& selType,
                         const ChoiceCover& covered) const;
    //! Whether a type has a resolution function: std_logic and the arrays built from
    //! it do, so several drivers are legal (IEEE 1076-2008 6.4.2.3)
    static bool isResolvedType(const VType& type) {
        if (type.typeName == "std_logic" || type.typeName == "std_logic_vector"
            || type.typeName == "unsigned" || type.typeName == "signed") {
            return true;
        }
        // A composite is resolved when every scalar subelement is (IEEE 1076-2008
        // 6.4.2.3); a record's fields and an array's element carry their own types
        if (type.isVector()) return type.elemp && isResolvedType(*type.elemp);
        if (type.kind == VType::RECORD) {
            if (type.fields.empty()) return false;
            for (const VField& field : type.fields.data()) {
                if (!isResolvedType(*field.type)) return false;
            }
            return true;
        }
        return false;
    }
    //! Emit `if (cond) $error(message); $finish;` as a module-level run-time check
    //! The statement that reports a run-time error and ends the run when `condp` holds
    AstNodeStmt* makeRuntimeErrorStmt(FileLine* flp, AstNodeExpr* condp,
                                      const std::string& message);
    void addRuntimeError(FileLine* flp, AstNodeExpr* condp, const std::string& message);
    bool aggregateBounds(const Expr& agg, const VType* indexp, int64_t& low, int64_t& high);
    //! Bounds an unconstrained array target takes from an aggregate's own choices
    void constrainAggregateType(const Expr& agg, VType& type);
    AstNodeStmt* lowerStmt(const Stmt& stmt);
    //! One concurrent assignment, with the statements an inlined call's locals produced
    void emitConcurrentAssign(const Concurrent& stmt);
    bool readsTime(const Concurrent& stmt) const;
    AstNodeStmt* lowerWire(const Concurrent& stmt);
    static bool holdsTarget(const Concurrent& stmt);
    void emitWire(FileLine* flp, AstNodeStmt* stmtsp, const std::vector<AstNodeExpr*>& signalps,
                  bool association = false);
    void emitAssociation(FileLine* flp, AstNodeStmt* stmtsp);
    void emitAsProcess(const Concurrent& conc);
    void addConcurrentSignals(const Concurrent& stmt, std::vector<AstNodeExpr*>& signalps);
    AstNodeStmt* lowerStmtList(const std::vector<StmtP>& stmts);
    AstNodeStmt* lowerStmtRange(const std::vector<StmtP>& stmts, std::size_t begin,
                                std::size_t end);
    AstNodeStmt* lowerIf(const Stmt& stmt);
    AstNodeStmt* lowerAssign(const Stmt& stmt, bool variable = false);
    //! An assignment to a slice whose width is a run-time value: one guarded write per
    //! possible width, since a selection node needs a static width
    AstNodeStmt* lowerDynamicSliceAssign(const Stmt& stmt, bool variable);
    bool isRunWidthSlice(const Expr& value);
    AstNodeExpr* lowerWideValue(const Expr& value, const VType& type);
    //! Split `(a, b) <= value` into one assignment per target, leftmost most significant
    bool aggregateTargetElements(const Expr& target, const Expr& value,
                                 std::vector<const Expr*>& elements);
    AstNodeStmt* lowerAggregateAssign(FileLine* flp, const Expr& target, const Expr& value,
                                      bool variable, bool continuous);
    void lowerProcess(const Process& process);
    //! Note a construct of the module that may simulate unlike the synthesized logic
    void auditNote(FileLine* flp, const std::string& message, bool sensitivity = false) {
        m_designp->auditNotes.push_back({m_modp, sensitivity, flp, message});
    }
    //! The signals of a sensitivity list. False if one is refused
    bool lowerSensitivity(const Process& process, std::vector<AstNodeExpr*>& signalps);
    void noteMissing(FileLine* flp, const std::vector<AstVar*>& missingps, bool concurrent);
    //! Decide what a process is, a register, a latch, logic or a simulation, and emit it so
    void emitActivation(Activation& activation);
    struct ActivationEmitter;
    void registerSubprograms(const std::vector<SubprogramDecl>& decls, int frame, int part = -1);
    void registerComponents(const std::vector<ComponentDecl>& components);
    bool subprogramMatches(const Expr& call, const SubprogramDecl& sub, std::string& why) const;
    static std::vector<std::pair<const FormalDecl*, std::string>>
    formalSlots(const SubprogramDecl& sub);
    bool markKind(const std::string& mark, VType::Kind& out) const;
    bool actualKind(const Expr& expr, VType::Kind& out) const;
    //! One expression's type as overload resolution sees it: whether it has one of its own
    //! and, when it does, that type
    struct ActualType final {
        bool known = false;
        VType type;
    };
    //! Types inferred while lowering one expression. A binary node types its whole left
    //! operand, so without this a chain of N operators infers N(N+1)/2 nodes. The map is
    //! empty whenever no expression is being lowered, and is dropped when one ends, since
    //! its entries refer to nodes of that expression.
    mutable std::map<uint64_t, ActualType> m_actualTypes;  // By serial
    //! Serials of the nodes of the expression being lowered. Only these are memoized, since the
    //! body of a function that it calls can have other types in the next call.
    mutable std::set<uint64_t> m_loweredNodes;
    //! Nesting of open memos, so only the outermost one collects nodes and clears
    mutable int m_memoDepth = 0;
    //! Keeps the inference results of one expression's nodes alive, from the statement that
    //! lowers it until the last nested lowering returns.
    struct TypeMemo final {
        const Lowering& lower;
        //! Keep the nodes of one expression while no other memo is open
        TypeMemo(const Lowering& lowering, const Expr& expr)
            : lower{lowering} {
            if (lower.m_memoDepth++ == 0) lower.collectExprNodes(expr, lower.m_loweredNodes);
        }
        //! Keep the nodes of an expression the lowering has not reached yet
        explicit TypeMemo(const Lowering& lowering)
            : lower{lowering} {
            ++lower.m_memoDepth;
        }
        ~TypeMemo() {
            if (--lower.m_memoDepth == 0) {
                lower.m_actualTypes.clear();
                lower.m_loweredNodes.clear();
            }
        }
        VL_UNCOPYABLE(TypeMemo);
    };
    //! Record the nodes of an expression, so its inference results can be kept
    static void collectExprNodes(const Expr& expr, std::set<uint64_t>& nodes);
    bool actualType(const Expr& expr, VType& out) const;
    bool actualTypeUncached(const Expr& expr, VType& out) const;
    bool actualTypeUnary(const Expr& expr, VType& out) const;
    bool actualTypeBinary(const Expr& expr, VType& out) const;
    bool predefinedBinaryType(const Expr& expr, VType& out) const;
    bool binaryResultType(FileLine* flp, const std::string& op, const VType& aType,
                          const VType& bType, VType& out) const;
    std::vector<VType> overloadedTypes(const Expr& expr) const;
    bool operatorTakes(FileLine* flp, const std::string& op, const VType& lhs, const VType& rhs,
                       const VType* contextp) const;
    bool pickOperandTypes(const Expr& expr, const VType* contextp, std::array<VType, 2>& types,
                          std::array<bool, 2>& overloaded) const;
    bool actualTypeName(const Expr& expr, VType& out) const;
    bool actualTypeIndex(const Expr& expr, VType& out) const;
    bool actualTypeAttr(const Expr& expr, VType& out) const;
    bool packageCallType(const Expr& name, VType& out) const;
    bool actualTypeCall(const Expr& expr, VType& out) const;
    bool formalType(const TypeSpec& spec, VType& out, const ScopeSave* scopep = nullptr) const;
    static bool typesMatch(const VType& formal, const VType& actual);
    static bool sameBaseType(const VType& lhs, const VType& rhs);
    static bool kindAccepts(VType::Kind formal, VType::Kind actual);
    //! Whether a value belongs to the target's base type, for an assignment, a return
    //! or a generic actual (IEEE 1076-2008 10.5.1, 10.5.2, 12.5)
    bool valueConforms(const VType& target, const Expr& value, const char* what,
                       bool checkShape = true) const;
    AstNodeExpr* lowerValue(const Expr& value, const VType& target, const char* what,
                            bool dead = false);
    void checkReturns(const SubprogramRef& ref) const;
    bool elementConforms(const VType& type, const Expr& value) const;
    bool operatorConforms(const Expr& expr) const;
    bool attributeConforms(const Expr& expr) const;
    bool qualifiedConforms(const Expr& expr) const;
    bool partsConform(const Expr& expr) const;
    void checkLength(const VType& target, const Expr& value, const AstNodeExpr* valuep,
                     const char* what) const;
    bool rangeConforms(const Expr& left, const Expr& right, bool discrete = true) const;
    bool choicesConform(const VType& selType, const std::vector<ExprP>& choices) const;
    static bool sameShape(const VType& target, const VType& value);
    //! Whether a type conversion's target and operand types are closely related
    //! (IEEE 1076-2008 9.3.6)
    static bool conversionRelated(const VType& target, const VType& source);
    //! Whether two operands of a logical operator have the same element type
    bool logicalOperandsConform(const Expr& a, const Expr& b, const VType& aLowered,
                                const VType& bLowered) const;
    //! Whether two operands of a relational operator have related base types
    bool relationalOperandsConform(const Expr& a, const Expr& b) const;
    bool formalsAccept(const Expr& call, const SubprogramRef& ref) const;
    bool formalsExact(const Expr& call, const SubprogramRef& ref) const;
    bool userDeclarationShadows(const Expr& call) const;
    bool callsLibrary(const Expr& call) const;
    std::vector<const SubprogramRef*> visibleSubprograms(const std::string& name) const;
    std::vector<const SubprogramRef*> namedSubprograms(const Expr& name) const;
    SubprogramDecl::Behaviour behaviourOf(const SubprogramRef& ref) const;
    const SubprogramDecl* resolveCall(const Expr& call, bool function,
                                      const SubprogramRef** foundpp = nullptr,
                                      const VType* contextp = nullptr);
    bool choosesByResult(const Expr& expr) const;
    const VType* baseContext(const Expr& expr, const TypeSpec& mark, VType& base,
                             const ScopeSave* scopep = nullptr) const;
    std::vector<const SubprogramRef*> userOperators(const Expr& expr, const VType* contextp,
                                                    bool withoutBody = false) const;
    //! Whether an infix or prefix expression is an operation of the language or of a standard
    //! package, which the folders know
    bool isPredefinedOperation(const Expr& expr) const {
        return m_universalOperands || userOperators(expr, nullptr, true).empty();
    }
    //! Whether both operands of a relation are universal integers. They are only converted, to a
    //! type that has operators of its own, if there is no other meaning (IEEE 1076-2008 9.3.6).
    static bool isUniversalRelation(const Expr& expr) {
        static const std::set<std::string> relations{"=", "/=", "<", "<=", ">", ">="};
        return expr.kind == Expr::BINARY && relations.count(expr.text)
               && isUniversalInteger(*expr.a) && isUniversalInteger(*expr.b);
    }
    mutable bool m_universalOperands = false;  // An operand of such a relation is folded
    bool userOperatorType(const Expr& expr, VType& out, bool& decided) const;
    // Compare with what the binder found (V3VhdlNativeLowerCompare.cpp)
    std::unordered_map<uint64_t, const SubprogramDecl*> m_comparedCalls;  // By Expr::serial
    const Declarations* comparing() const;
    void compareName(const Expr& expr, const AstVar* varp) const;
    void compareCall(const Expr& expr, const SubprogramDecl* subp) const;
    void compareExpr(const Expr& expr, AstNodeExpr* resultp) const;
    //! Give an expression that stands for another one its binding
    static void bindLike(Expr& expr, const Expr& other) {
        expr.role = other.role;
        expr.declp = other.declp;
        expr.basep = other.basep;
    }
    AstNodeExpr* lowerUserOperator(const Expr& expr, const VType* contextp, bool& found);
    //! Bind a name of the callee, over an enclosing name of the same spelling it hides
    static void bindName(InlineEnv& env, const std::string& name, InlineBinding&& binding);
    //! The formals hide what the scope of the declaration calls by their names, so a value
    //! known only at run time is not mistaken for a constant (IEEE 1076-2008 12.3)
    void hideFormals(const SubprogramDecl& subp);
    void captureBaseFor(const SubprogramRef& ref, ScopeSave& base, InlineEnv& env);
    AstNodeExpr* inlineBinding(FileLine* flp, const std::string& name, bool write) const;
    static bool takeFormalType(const VType& formalType, bool named, VType& type);
    bool evalFormalDecls(const SubprogramDecl& sub, const std::set<std::string>& given,
                         const ScopeSave& base, InlineEnv& env,
                         std::map<const FormalDecl*, VType>& types, InlineEnv& defaults);
    //! A variable that stands for an actual in the body of a call
    struct FormalCopy final {
        AstVar* varp = nullptr;
        AstNodeExpr* actualp = nullptr;  // The actual, as it is read. Owned.
        AstNodeStmt* startp = nullptr;  // Gives the variable its first value
        AstNodeStmt* backp = nullptr;  // Gives the actual the last value
        std::string name;
        bool back = false;  // The mode is not in
        bool fresh = false;  // It starts at the default value of its type
        bool composite = false;  // It is an array or a record
        bool position = false;  // It holds an index in the place of another one
    };
    using Copies = std::vector<FormalCopy>;
    void copyActual(const std::string& name, InlineBinding& binding, PortMode mode,
                    const Expr* sourcep, Copies& copies);
    static void dropCopies(Copies& copies);
    void settleCopies(Copies& copies, AstNodeStmt*& stmtsp);
    //! Part of a variable of an evaluated body
    struct EvalPlace final {
        std::shared_ptr<EvalVar> evalp;  // The variable
        int lsb = 0;
        int width = 0;
        VType type;  // Type of the part
        bool real = false;  // It holds the bits of a real
    };
    //! The variables that the formals of mode out and inout of an evaluated procedure stand for
    using EvalBacks = std::vector<std::pair<std::shared_ptr<EvalVar>, EvalPlace>>;
    bool bindSubprogramFormals(const Expr& call, const SubprogramDecl& sub, const ScopeSave& base,
                               InlineEnv& env, Copies* copiesp, EvalBacks* backsp);
    AstNodeExpr* lowerFunctionCall(const Expr& call, const VType* contextp,
                                   const SubprogramRef* forcedp = nullptr);
    void noteCallType(const Expr& call, AstNodeExpr* resultp, const VType& type);
    AstNodeExpr* holdInTemp(FileLine* flp, const std::string& name, AstNodeExpr* valuep);
    AstNodeExpr* lowerExternalName(const Expr& expr);
    const AliasInfo* localAlias(const Expr& name) const;
    AstNodeExpr* evaluate(const Expr& call, const SubprogramRef& ref, InlineEnv& env,
                          const ScopeSave& base);
    AstConst* evalConst(FileLine* flp, AstNodeExpr* valuep);
    bool evalTest(const Expr& cond, bool& value);
    bool evalFormal(const Expr& actual, InlineBinding& binding, PortMode mode, EvalPlace&& place,
                    EvalBacks& backs);
    const Expr* evalBase(const Expr& name, EvalPlace& place) const;
    bool findPlace(const Expr& name, AstNodeExpr*& readp, EvalPlace& place);
    AstNodeExpr* evalPlace(const Expr& target, EvalPlace& place);
    void evalStore(const EvalPlace& place, AstConst* valuep);
    bool evalAssign(const Stmt& stmt);
    bool evalProcedure(const Stmt& stmt, int depth);
    bool evalReport(const Stmt& stmt);
    bool lowerUnseen(const Expr& expr, const VType* contextp);
    bool lowerUnseenBounds(const Expr& left, const Expr& right, const VType* indexp);
    EvalEnd evalReturn(const Stmt& stmt);
    EvalEnd evalCase(const Stmt& stmt, int depth);
    EvalEnd evalLoop(const Stmt& stmt, int depth);
    EvalEnd evalStmts(const std::vector<StmtP>& stmts, int depth);
    AstNodeStmt* lowerProcedureCall(const Expr& callExpr);
    //! Result of a function expanded as statements
    struct FnExpansion final {
        AstNodeExpr* valuep = nullptr;  // The result
        VType type;  // Its type, if its data type does not have all of it
    };
    AstNodeStmt* expandSubprogram(const Expr& callExpr, const SubprogramDecl& subp, InlineEnv& env,
                                  ScopeSave& base, FnExpansion* fnp);
    bool changesObjects(const AstNodeStmt* stmtsp) const;
    AstNodeStmt* runBody(const Expr& call, const SubprogramDecl& subp, InlineEnv& env,
                         ScopeSave& base, AstNodeStmt* prologsp, Copies& copies, FnExpansion* fnp);
    void settleResult(const Expr& call, FnExpansion& fn, AstNodeStmt*& stmtsp);
    AstNodeExpr* returnValue(const Stmt& stmt, VType& type);
    AstNodeStmt* lowerReturn(const Stmt& stmt);
    //! A body being run or expanded: its scope and its bindings, which are deleted at the end
    class BodyScope final {
        Lowering& m_lowering;
        const SubprogramDecl& m_subp;
        InlineEnv& m_env;
        InlineEnv* const m_outerEnvp;
        const ScopeSave m_outer;
        bool m_entered = false;

    public:
        BodyScope(Lowering& lowering, FileLine* flp, const SubprogramDecl& subp, InlineEnv& env,
                  const ScopeSave& base);
        ~BodyScope();
        //! False if the recursion does not end, which is reported
        bool entered() const { return m_entered; }
        VL_UNCOPYABLE(BodyScope);
    };
    bool sizedReturn(const SubprogramDecl& subp, VType& type);
    bool declareLocals(const SubprogramDecl& subp, InlineEnv& env, bool evaluated,
                       AstNodeStmt*& initsp);
    bool isLineOutput(const Stmt& stmt) const;
    //! `uniform` of ieee.math_real: its seed steps and the real result
    AstNodeStmt* lowerUniform(const Expr& callExpr);
    static void deleteInlineEnv(InlineEnv& env);
    static InlineEnv cloneInlineEnv(const InlineEnv& env);

public:
    //! Whether an index range of a port comes from the instance rather than the entity
    bool unconstrainedPort(const EntityUnit& entity, const PortDecl& port) const;
    //! Fold a static expression to a constant, or null when one operand is not static
    static AstConst* foldStatic(AstNodeExpr* exprp);
    explicit Lowering(AstNetlist* rootp, const PackageTable::Impl* packagesp = nullptr,
                      const ModuleMap* modulesp = nullptr, Design* designp = nullptr)
        : m_rootp{rootp}
        , m_modulesp{modulesp}
        , m_packagesp{packagesp}
        , m_designp{designp} {}
    ~Lowering() {
        for (AstNodeExpr* const originp : m_origins) originp->deleteTree();
    }
    VL_UNCOPYABLE(Lowering);

    bool emit(const EntityUnit& entity, const Architecture& arch, AstModule* modp,
              const GenericBindings* bindingsp = nullptr,
              const PortBoundsMap* portBoundsp = nullptr);
    AstNode* lowerInstance(const Concurrent& conc);
    //! One generic of an entity, as seen from an instance's generic map
    struct InstanceGeneric final {
        const GenericDecl* declp;  // The generic declaration
        std::string folded;  // Folded name
        std::string spelling;  // As written
    };

    //! State shared while binding one instance's port associations
    struct InstancePortBind final {
        const Concurrent& conc;  // Instance statement binding the ports
        const EntityUnit* entityp;  // Entity being instantiated, null when unknown
        bool defaultError;  // The port default was rejected, with its error reported
        // Assignments converting outputs onto their actuals, each with the temporary it reads
        std::vector<std::pair<std::unique_ptr<Concurrent>, VarInfo>> conversions;
    };

    bool emitPrelude(const EntityUnit& entity, const Architecture& arch,
                     const GenericBindings* bindingsp);
    void emitEntityDecls(const EntityUnit& entity, const Architecture& arch);
    void emitPorts(const EntityUnit& entity, const PortBoundsMap* portBoundsp);
    //! Declare a view port: the record as an internal signal and one port per element
    void emitViewPort(const EntityUnit& entity, const PortDecl& port, int& pinNum);
    //! The view a port declares, found in this scope or in the entity's packages
    bool findPortView(const EntityUnit& entity, const PortDecl& port, VType& objType,
                      ViewInfo& view);
    //! Resolve a view name, or an alias of one, to its record type and element directions
    bool findViewByName(const EntityUnit* entityp, const std::string& name, const std::string& pkg,
                        bool converse, VType& out, int depth = 0);
    //! Replace the associations of view ports by one association per element
    bool bindConvertedPort(InstancePortBind& ctx, AstVar* portp, const PortAssoc& assoc,
                           const VType& portType, AstNodeExpr*& actualp);
    bool expandViewAssocs(const Concurrent& conc, const EntityUnit* entityp);
    const std::vector<PortAssoc>& instanceAssocs(const Concurrent& conc) const;
    //! Name what an instance of a component associates by position or leaves to a default
    void mapComponentAssocs(const Concurrent& conc);
    //! See what the actual of an association sees where it is written
    void enterActualScope(const PortAssoc& assoc);
    void emitArchitectureDecls(const Architecture& arch);

    const Architecture* selectInstanceArchitecture(const Concurrent& conc,
                                                   const EntityUnit& entity);
    static void freeGenericBindings(GenericBindings& bindings);
    bool bindTypeGeneric(const PortAssoc& assoc, const std::string& folded,
                         GenericBindings& bindings);
    bool bindSubprogramGeneric(const PortAssoc& assoc, const std::string& folded,
                               GenericBindings& bindings);
    bool bindRealGeneric(const PortAssoc& assoc, const std::string& folded,
                         GenericBindings& bindings);
    bool bindStringGeneric(const InstanceGeneric& item, const PortAssoc& assoc,
                           GenericBindings& bindings);
    bool bindValueGeneric(const Concurrent& conc, const EntityUnit& entity,
                          const InstanceGeneric& item, const PortAssoc& assoc,
                          GenericBindings& bindings);
    bool bindOneGeneric(const Concurrent& conc, const EntityUnit& entity,
                        const InstanceGeneric& item, const PortAssoc* assocp,
                        GenericBindings& bindings);
    bool bindInstanceGenerics(const Concurrent& conc, const EntityUnit& entity,
                              GenericBindings& bindings);

    bool lookupInstanceModule(const Concurrent& conc, AstModule*& modp,
                              const EntityUnit*& entityp);
    bool checkComponentConformance(const Concurrent& conc, const EntityUnit& entity);
    bool selectInstanceArchitecture(const Concurrent& conc, const EntityUnit* entityp,
                                    AstModule*& modp);
    bool specializeInstancePorts(const Concurrent& conc, const EntityUnit* entityp,
                                 AstModule*& modp, PortBoundsMap& portBounds);
    bool collectInstancePorts(const Concurrent& conc, AstModule* modp,
                              std::vector<AstVar*>& ports);
    static const VField* findRecordField(const VType& rec, const std::string& member);
    AstNodeExpr* instanceDeclaredDefault(const Concurrent& conc, const EntityUnit* entityp,
                                         const AstVar* portp, const VType& aggType,
                                         const VType& portType, bool& defaultError);
    bool isObjectName(const Expr& expr);
    bool isConvertedName(const Expr& actual);
    AstNodeExpr* lowerInput(const Expr& actual, const VType& type);
    bool bindWholePort(InstancePortBind& ctx, AstVar* portp, const PortAssoc& assoc,
                       const VType& aggType, const VType& portType, AstNodeExpr*& actualp);
    bool bindPartialPort(InstancePortBind& ctx, AstVar* portp,
                         const std::vector<const PortAssoc*>& assocs, const VType& portType,
                         AstNodeExpr*& actualp);
    bool resolveFormalPart(const AstVar* portp, const PortAssoc& assoc, const Expr& part,
                           const VType& portType, VType& type, int& lsb);
    bool bindInstancePort(InstancePortBind& ctx, AstVar* portp, size_t portIndex, AstPin*& pinsp);
    bool hasDeferredConsts() const { return !m_deferredConsts.empty(); }
    void scanBodyIntConsts(const std::vector<PackageUnit>& packages);
    std::string deferredOwner() const {
        return m_deferredConsts.empty() ? std::string{} : m_deferredConsts.front().owner;
    }

    void emitPackage(const PackageUnit& pkg, PackageTable::Impl& table,
                     const GenericBindings* bindingsp = nullptr,
                     const std::string& publishName = {});
    void emitPackageSignal(const PackageUnit& pkg, const Decl& decl, const std::string& pubName,
                           const PackageTable::Impl& table);
    void completeDeferredConsts();
    PackageInfo publishedInfo(const PackageUnit& pkg, const PackageInfo* specp);
    void instantiatePackage(const std::vector<PackageUnit>& packages, const PackageInstance& inst,
                            PackageTable::Impl& table);
};

// Helpers shared by the lowering translation units
bool predefinedUnit(const std::string& unit, int64_t& out);
bool physicalValue(const Design& design, const Expr& expr, int64_t& out);
void addPhysicalUnits(const TypeDecl& decl, Design& design);
bool mentionsRealValue(const Expr& expr);
//! A function of ieee.math_real that this frontend folds and lowers on doubles
bool isMathRealFunction(const std::string& name);
bool isIndexRangeAttribute(const std::string& attribute);
bool aggregateHasOthers(const Expr& expr);
VType cloneArrayChain(const VType& type);
V3Number realBits(FileLine* flp, double value);
std::string stringTextOfConst(AstConst* constp);
std::string logicTextOfConst(const AstConst* constp);
bool astHasZ(AstNode* nodep);
bool hasMetavalues(const VType& type);
AstConst* makeStartValue(FileLine* flp, const VType& type);
void errorCaseCoverage(FileLine* flp);
bool selectedBits(AstVarRef* refp, int& lsb, int& width);
bool homograph(const SubprogramDecl& lhs, const SubprogramDecl& rhs);
bool isLogicLiteral(const Expr& expr);
bool readsFile(const SubprogramDecl& subp);
std::string exactText(double value);
bool isUnconstrainedMark(const std::string& mark);
bool isVectorKind(const VType::Kind kind);
bool fileReadValue(const std::string& line, size_t& pos, int width, bool hex, std::string& bits);
bool unconstrainedVectorSpec(const TypeSpec& spec);
void clearHighZ(AstNodeExpr* exprp);
AstNodeExpr* highZMask(AstNodeExpr* nodep,
                       const std::unordered_map<const AstVar*, AstVar*>& maskps);
bool isBuiltinGenericMark(const std::string& mark);
bool memberTypeUnconstrained(const TypeSpec& type);

}  // namespace vhdlnative
#endif  // Guard
