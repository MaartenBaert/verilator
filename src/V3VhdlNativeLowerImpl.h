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
#include "V3VhdlNativeBind.h"
#include "V3VhdlNativeLower.h"
#include "V3VhdlNativeTypes.h"

#include <array>
#include <cstdio>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vhdlnative {

//! Maximum iterations folded out of a static loop or generate
static constexpr int64_t MAX_FOLD_ITERATIONS = 4096;
//! Maximum loop iterations of a call that is evaluated (Lowering::evaluate)
static constexpr int64_t MAX_EVAL_ITERATIONS = 1 << 20;
//! Memory for the results of calls that are kept in case the same call comes again
static constexpr std::size_t MAX_RESULT_BYTES = 1 << 26;
static constexpr int MAX_RECURSION_DEPTH = 64;  // Nested inlinings of one function
//! Largest number of nodes that copies of one value may add, see isLargeToCopy
static constexpr int MAX_LOCAL_VALUE_NODES = 32;
//! Whether a value is held in a temporary, where statements can run, instead of copied into each
//! place that reads it. What counts is all that the copies add. The value itself can have many
//! copies of what an inner call or operation reads, so with a bound for each copy the code would
//! still multiply at each level.
inline bool isLargeToCopy(const AstNodeExpr* valuep, int reads = 2) {
    // A read of the temporary is one node too
    return static_cast<int64_t>(reads - 1) * (valuep->nodeCount() - 1) >= MAX_LOCAL_VALUE_NODES;
}
//! Largest number of unknowns in the recorded value of a variable. Each iteration of an unrolled
//! loop that sums elements would otherwise add one.
static constexpr std::size_t MAX_KNOWN_TERMS = 16;
//! Maximum number of values an integer choice range expands to; a wider one is a comparison,
//! so a design with many wide ranges does not turn into that many case items. A range of another
//! type has at most the literals that the source writes out.
static constexpr int64_t MAX_EXPANDED_RANGE_VALUES = 16;

//! What the name of an object or an enumeration literal stands for
struct Object final {
    enum Kind : uint8_t {
        VARIABLE,  // A signal, a variable, or a constant with a value that elaboration gives
        INTEGER,  // A constant of an integer or enumeration type, or a loop parameter
        REAL,  // A constant
        CONSTANT,  // Any other constant
        LITERAL,  // An enumeration literal
        ALIAS  // Another name for an object or a part of one
    } kind = VARIABLE;
    VType type;  // Resolved type, see `typed`
    bool typed = false;  // The type is known
    bool constant = false;  // VARIABLE: it is a constant
    AstVar* varp = nullptr;  // VARIABLE
    const Expr* initp = nullptr;  // VARIABLE: the value of a constant
    int64_t intValue = 0;  // INTEGER
    double realValue = 0.0;  // REAL
    std::shared_ptr<AstConst> valuep;  // CONSTANT, LITERAL
    // ALIAS: what it is another name for. The type is the one of the subtype indication.
    const Expr* designatorp = nullptr;
    const Region* unitp = nullptr;  // ALIAS: the package that publishes it, or null

    Object() = default;
    Object(AstVar* varp_, const VType& type_)
        : type{type_}
        , typed{true}
        , varp{varp_} {}
    bool isVariable() const { return kind == VARIABLE; }
    bool isAlias() const { return kind == ALIAS; }
    bool isInteger() const { return kind == INTEGER; }
    //! Its type, null if that is not known
    const VType* typep() const { return typed && kind != ALIAS ? &type : nullptr; }
};
using ObjectMap = std::map<const Declaration*, Object>;
using TypeMap = std::map<const Declaration*, VType>;  // Types, subtypes and views

struct ScopeSave;

//! What a call calls, or what a generic subprogram stands for
struct SubprogramRef final {
    const SubprogramDecl* declp = nullptr;  // The declaration, or the body once it is known
    const Declaration* standardp = nullptr;  // The one of a standard package or type instead
    int part = -1;  // Index in m_localParts of the nested part that declares it, or -1
    int frame = -1;  // Active inline frame that owns it, or -1
    const Region* unitp = nullptr;  // Package or package instance that it is written in, or null
    //! What its body sees where a declarative part of an entity or process declares it, or a
    //! package instance in one
    const ScopeSave* scopep = nullptr;
};

struct PackageInfo final {
    bool instance = false;  // Of a generic package
    AstNodeModule* modp = nullptr;  // Where its variables are, if it has any
    ObjectMap objects;  // Also those of its body
    TypeMap types;  // Also those of its body
    std::map<const Declaration*, SubprogramRef> subprograms;  // Also those of its body
};

struct PackageTable::Impl final {
    std::unordered_map<const Region*, PackageInfo> packages;  // By that of the specification
};

//! Statically bound value of one generic actual
struct GenericBinding final {
    bool isInt = false;  // Value is an integer, in intValue
    int64_t intValue = 0;  // Integer value, when isInt
    bool isReal = false;  // Value is a real, in realValue
    double realValue = 0.0;  // Real value, when isReal
    bool isType = false;  // Actual is a type mark, in typeValue
    VType typeValue;  // The actual type mark of a generic type parameter
    VType valueType;  // Of any other value: the declared type, with the bounds of the actual
    AstConst* valuep = nullptr;  // Typed constant; cloned when registered, else owned here
    bool isSubprogram = false;  // It is in m_genericActuals

    //! Everything about the actual that the unit may depend on, as text. Two actuals with the same
    //! one can share a module. That of a subprogram is in subprogramKey.
    std::string keyText() const {
        if (isType) return typeValue.keyText();
        if (isInt) return std::to_string(intValue);
        if (isReal) return exactText(realValue);
        if (isSubprogram) return "";
        const V3Number& num = valuep->num();
        return valueType.keyText() + "="
               + (num.isDouble() ? exactText(num.toDouble()) : num.ascii());
    }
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

//! The bounds of an array or a slice, to check an index or a slice against
struct CheckBounds final {
    std::unique_ptr<AstNodeExpr, NodeDeleter> leftp;
    std::unique_ptr<AstNodeExpr, NodeDeleter> rightp;
    bool ascending;
    CheckBounds(AstNodeExpr* leftp_, AstNodeExpr* rightp_, bool ascending_)
        : leftp{leftp_}
        , rightp{rightp_}
        , ascending{ascending_} {}
};

//! What is known about an integer: a constant plus a sum of unknowns with integer factors. An
//! unknown is a number that stands for one version of an object, or for an operation that is
//! not looked into, on known operands. It holds no name and no expression, so it means the same
//! wherever it is used. The arithmetic wraps, as that of the model does.
class KnownValue final {
    std::map<int, uint64_t> m_terms;  // Factor of each unknown, never 0
    uint64_t m_constant = 0;  // The known part of the sum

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

//! Module-level declarations a process hides, restored when it ends
struct ScopeSave final {
    LayeredMap<ObjectMap> objects;  // See m_objects
    LayeredMap<TypeMap> types;  // See m_types
    LayeredMap<std::map<const Declaration*, SubprogramRef>> subprograms;  // See m_subprograms
    int serial = 0;  // Of a nested declarative part: tells the iterations of a generate apart
};

//! The name of the type that a mark denotes if it is one of a standard package, else empty
const std::string& standardMark(const Declaration* declp);
const std::string& standardMark(const TypeSpec& spec);
//! Whether a type or subtype of a standard package has a resolution function
bool isResolvedMark(const std::string& mark);
bool isVectorMark(const std::string& mark);
//! Whether a mark is one of fixed_pkg
bool isFixedMark(const std::string& mark);

class BoundsRule;

//! Order variables of one module by source position, then name, for stable emission
struct AstVarLess final {
    bool operator()(const AstVar* const ap, const AstVar* const bp) const {
        // The variables of each call of a subprogram have the same position, and the name is a
        // quicker way to tell these apart than the rest of a FileLine, which has all warnings
        const FileLine* const aflp = ap->fileline();
        const FileLine* const bflp = bp->fileline();
        if (!aflp->equalFirstLineCol(*bflp)) return aflp->operatorCompare(*bflp) < 0;
        if (ap->name() != bp->name()) return ap->name() < bp->name();
        // Not reached for two variables of one module, whose names differ
        return std::less<const AstVar*>{}(ap, bp);
    }
};

//! The same for declarations
struct DeclarationLess final {
    bool operator()(const Declaration* const ap, const Declaration* const bp) const {
        if (ap == bp) return false;
        const int cmp = ap->flp && bp->flp ? ap->flp->operatorCompare(*bp->flp) : 0;
        if (cmp != 0) return cmp < 0;
        if (ap->name != bp->name) return ap->name < bp->name;
        return std::less<const Declaration*>{}(ap, bp);
    }
};

class Lowering final {
    AstNetlist* const m_rootp;  // Netlist to emit into
    const StandardTypes& m_std;  // Types of standard packages
    AstNodeModule* m_modp = nullptr;  // Module being emitted
    //! What the bodies of a package see, valid only for the exports it came from
    struct PackageScope final {
        size_t serial = 0;  // Exports serial of the package table when it was built
        ScopeSave scope;  // The declarations a body of the package sees
    };
    //! The bits of a constant from `lsb`
    static V3Number partOf(const AstConst& whole, int lsb, int width) {
        if (width == whole.width()) return whole.num();
        V3Number num{whole.fileline(), width, 0u};
        num.opSel(whole.num(), lsb + width - 1, lsb);
        return num;
    }
    //! A variable of a body that `evaluate` runs
    struct EvalVar final {
        AstConst* valuep;
        const int speculation = Speculation::innermost();  // Where the variable was made
        explicit EvalVar(AstConst* initp)
            : valuep{initp} {}
        ~EvalVar() { valuep->deleteTree(); }
        //! The value of a part
        V3Number read(int lsb, int width) const { return partOf(*valuep, lsb, width); }
        //! Give a part a value, or all of it if that has its width
        void store(int lsb, const V3Number& num) {
            if (num.width() == valuep->width()) {
                valuep->num() = num;
            } else {
                valuep->num().opSelInto(num, lsb, num.width());
            }
        }
        VL_UNCOPYABLE(EvalVar);
    };
    //! One name bound during subprogram inlining: an expression value, or an lvalue
    struct InlineBinding final {
        AstNodeExpr* exprp = nullptr;  // Bound expression, cloned at each use; null for a variable
        bool lvalue = false;  // exprp denotes a writable location (an out/inout parameter)
        VType type;  // Resolved type of the bound value, for attributes of the name
        std::shared_ptr<EvalVar> evalp;  // Variable, which the bodies in its scope share
        AstNodeExpr* nodep() const { return evalp ? evalp->valuep : exprp; }
    };
    using InlineEnv = std::map<const Declaration*, InlineBinding>;  // Bindings while inlining
    //! An active inlining: the body, the scope its callee captures, and its bindings
    struct InlineFrame final {
        const SubprogramDecl* declp = nullptr;  // The subprogram body being inlined
        FileLine* callp = nullptr;  // Where it is called
        const Region* unitp = nullptr;  // As in SubprogramRef
        ScopeSave liveScope;  // Grows with procedure locals
        InlineEnv* envp = nullptr;  // Bindings of this inlining
        int serial = 0;  // Tells the inlinings of a subprogram apart
        std::vector<AstVar*> filevarps;  // Its files, which close at its end
    };
    //! Active bindings, referenced before the scope tables: a callee owns its map while
    //! its body lowers, so nested lowering sees it
    InlineEnv m_ownEnv;  // Bindings outside any inlining: always empty
    InlineEnv* m_inlinep = &m_ownEnv;  // Bindings of the innermost active inlining
    InlineEnv& activeEnv() { return *m_inlinep; }
    const InlineEnv& activeEnv() const { return *m_inlinep; }
    std::deque<InlineFrame> m_inlineFrames;  // Active inlinings, innermost last
    int m_inlineSeq = 0;  // Number of inlinings so far
    void pushInlineFrame(const SubprogramRef& ref, FileLine* callp, InlineEnv& env) {
        m_inlineFrames.emplace_back();
        InlineFrame& frame = m_inlineFrames.back();
        frame.declp = ref.declp;
        frame.callp = callp;
        frame.unitp = ref.unitp;
        frame.envp = &env;
        frame.serial = ++m_inlineSeq;
    }
    std::map<const SubprogramDecl*, int> m_functionDepth;  // Active inlinings of a subprogram
    std::set<const Declaration*> m_foldedLines;  // Line variables of evaluated bodies
    int m_recursiveCalls = 0;  // Recursive inlinings under the outermost call
    //! How a statement that `evaluate` runs ended
    enum class EvalEnd : uint8_t { NORMAL, EXIT, NEXT, RETURN, FAILED };
    int64_t m_evalIterations = 0;  // Loop iterations run under the outermost evaluated call
    std::string m_evalLabel;  // Loop label of the EXIT or NEXT being taken, empty for innermost
    AstConst* m_evalResultp = nullptr;  // Value of the RETURN being taken
    VType m_evalResultType;  // Its type
    //! What the calls of pure functions under the outermost evaluated one gave, by the function
    //! and the values of its formals. A null value is a failure.
    std::map<std::string, std::pair<std::shared_ptr<EvalVar>, VType>> m_evalResults;
    std::size_t m_evalResultBytes = 0;  // Of the keys and the values
    void forgetResults();
    void rememberResult(const std::string& key, AstConst* valuep, const VType& type);
    bool m_evaluating = false;  // Within `evaluate`
    //! With --debug-check: each call that may have an effect, in the expressions of one statement,
    //! has to be lowered once in the longest path
    class CallCheck final {
        friend class Lowering;
        using Counts = std::map<uint64_t, int>;  // By Expr::source
        Lowering& m_lowering;  // Lowering whose calls are counted
        CallCheck* const m_outerp;  // That of the statement around this one
        std::map<uint64_t, const Expr*> m_calls;
        Counts m_counts;  // Of those that were evaluated
        std::set<uint64_t> m_skipped;  // Calls that need not be lowered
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
    //! A value that was lowered before the aggregate it is in, see typeAhead
    struct AheadValue final {
        uint64_t serial;  // Of the expression
        AstNodeExpr* nodep;  // Null once lowerExpr has returned it
        VType type;
    };
    std::vector<AheadValue> m_ahead;  // Those of the body being lowered
    //! Around the sizing and the lowering of an aggregate. Drops the values that nothing used.
    class AheadScope final {
        Lowering& m_lowering;  // Lowering whose values these are
        const std::size_t m_before;  // Number of the older ones

    public:
        explicit AheadScope(Lowering& lowering)
            : m_lowering{lowering}
            , m_before{lowering.m_ahead.size()} {}
        ~AheadScope() {
            for (; m_lowering.m_ahead.size() > m_before; m_lowering.m_ahead.pop_back()) {
                AstNodeExpr* const nodep = m_lowering.m_ahead.back().nodep;
                if (nodep) nodep->deleteTree();
            }
        }
        VL_UNCOPYABLE(AheadScope);
    };
    //! What is lowered while one exists only tells a type. The statements it calls are dropped and
    //! its changes of evaluated variables undone, so that it can be lowered again in its turn.
    class TypeProbe final {
        Lowering& m_lowering;  // Lowering whose state is restored
        TypeProbe* const m_outerp;  // The one around this one
        CallCheck* const m_callCheckp;  // The one before, which counts no call of the probe
        AstNodeStmt* const m_outerPendingp;  // Pending statements before
        struct Change final {
            std::shared_ptr<EvalVar> evalp;  // The variable
            int lsb;  // The part that was changed
            V3Number before;  // Its value
        };
        std::vector<Change> m_changes;
        const std::map<uint64_t, SharedValue> m_shared;  // Those before
        std::vector<AheadValue> m_outerAhead;  // Values lowered ahead before

    public:
        explicit TypeProbe(Lowering& lowering)
            : m_lowering{lowering}
            , m_outerp{lowering.m_typeProbep}
            , m_callCheckp{lowering.m_callCheckp}
            , m_outerPendingp{lowering.takePendingStmts()}
            , m_shared{lowering.m_shared} {
            m_lowering.m_typeProbep = this;
            m_lowering.m_callCheckp = nullptr;
            m_outerAhead.swap(lowering.m_ahead);
        }
        ~TypeProbe() {
            m_lowering.m_ahead.swap(m_outerAhead);
            m_lowering.m_typeProbep = m_outerp;
            m_lowering.m_callCheckp = m_callCheckp;
            m_lowering.m_shared = m_shared;
            m_lowering.discardPendingStmts();
            m_lowering.m_pendingStmtp = m_outerPendingp;
            for (auto it = m_changes.rbegin(); it != m_changes.rend(); ++it) {
                it->evalp->store(it->lsb, it->before);
            }
        }
        void noteChange(const std::shared_ptr<EvalVar>& evalp, int lsb, int width) {
            m_changes.push_back(Change{evalp, lsb, evalp->read(lsb, width)});
        }
        VL_UNCOPYABLE(TypeProbe);
    };
    TypeProbe* m_typeProbep = nullptr;  // The innermost one
    bool m_evalReports = false;  // A report or a failing assert prevents evaluating its call
    //! What is tried need not work: nothing is reported, and what needs the result tells why there
    //! is none
    class Trying final {
        std::vector<Design::LengthError>& m_errors;  // Of the design
        std::size_t m_found;  // Those found before
        const bool m_nested = Speculation::active();  // What this is part of is tried too
        const Speculation m_speculation;  // Keeps errors from being reported

    public:
        explicit Trying(Lowering& lowering)
            : m_errors{lowering.m_designp->lengthErrors}
            , m_found{m_errors.size()} {}
        ~Trying() { m_errors.resize(m_found); }
        bool failed() const { return m_speculation.failed() || m_errors.size() != m_found; }
        //! There is a result if only the length of a value was wrong, which is then reported
        bool keep() {
            if (!m_speculation.failed() && !m_nested) m_found = m_errors.size();
            return !failed();
        }
        VL_UNCOPYABLE(Trying);
    };
    //! The subprograms of this unit and of the parts and bodies around what is lowered, and what
    //! each generic one stands for. Those of a package are in its PackageInfo.
    LayeredMap<std::map<const Declaration*, SubprogramRef>> m_subprograms;
    //! Calls of generic subprograms whose actual is an operator or function of a standard package,
    //! written as that, by the serial of the call and the actual
    mutable std::map<std::pair<uint64_t, const Declaration*>, ExprP> m_instantiated;
    bool m_passive = false;  // Lowering the entity statement part, which may not assign
    ScopeSave m_moduleScope;  // Module declarative part, hidden by processes
    //! Scopes of the enclosing block, generate and process declarative parts, innermost last;
    //! a subprogram such a part declares evaluates against it
    std::deque<ScopeSave> m_localParts;
    int m_partSeq = 0;  // Number of such parts so far
    //! What the generic subprograms of the instance being lowered stand for. The scope of one may
    //! be in the lowering of the parent.
    std::map<const Declaration*, SubprogramRef> m_genericActuals;
    int m_procVarSeq = 0;  // Disambiguates procedure local variables
    //! The objects and enumeration literals of this unit and of the parts around what is lowered.
    //! Those of a package are in its PackageInfo, see findObject.
    LayeredMap<ObjectMap> m_objects;
    std::deque<Declaration> m_ownDecls;  // Of signals that no declaration of the source declares
    //! Statements produced while lowering an expression, emitted before the statement
    AstNodeStmt* m_pendingStmtp = nullptr;
    //! Whether statements can run here, before the one being lowered. Otherwise the value of each
    //! call is needed during elaboration.
    bool m_materializeLocals = false;
    //! While one exists, statements can run here
    class StatementSink final {
        Lowering& m_lowering;  // Lowering whose state is restored
        const bool m_outer;  // Whether they could before
        const bool m_outerReports;  // The m_evalReports before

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
        Lowering& m_lowering;  // Lowering whose state is restored
        const KnownObjects m_entry;  // What was known where the scope begins

    public:
        explicit KnownScope(Lowering& lowering)
            : m_lowering(lowering)  // Need () or GCC 4.8 false warning
            , m_entry{lowering.m_known.snapshot()} {}
        ~KnownScope() { m_lowering.setKnown(m_entry); }
        VL_UNCOPYABLE(KnownScope);
    };
    void setKnown(const KnownObjects& known) { m_known = known; }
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
    //! A constant or a type of a package that only the pass of its body can complete
    struct DeferredDecl final {
        const Decl* constp;  // Null for a type
        const TypeDecl* typep;
        const Region* ownerp;  // Package that declared it
    };
    //! An object whose value before its first driver depends on what drives it
    struct DefaultObject final {
        AstVar* varp;
        VType type;
        AstNodeStmt* initp;  // Assignment of a port's declared default, null for the implicit one
    };
    std::vector<DefaultObject> m_defaultObjects;  // Of the module, until its drivers are known
    std::vector<DeferredDecl> m_deferred;  // In the order of the declarations
    const Region* m_unitp = nullptr;  // Package being emitted, which owns its deferred constants
    //! Counts the packages emitted into the table, so a frozen inline visibility of one
    //! knows whether the package exports changed after it was taken
    size_t m_packageSerial = 1;
    int m_blockDepth = 0;  // Block statements around the construct being emitted
    std::string m_entityName;  // Folded name of the entity whose architecture is emitted
    std::string m_archName;  // Folded name of the architecture that is emitted
    //! The types, subtypes and views of this unit and of the parts around what is lowered, like
    //! the objects in m_objects, see findType
    LayeredMap<TypeMap> m_types;
    //! The generic bindings of the instance whose port map lowers, so a port default
    //! that names the entity's own generics sees the values this instance binds
    GenericBindings m_instanceBindings;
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
    void resolveTest(const EventTest& test, AstNode* nodesp, AstNodeExpr* eventp,
                     AstNodeExpr* levelp);
    static bool holdsWithoutEvent(const AstNodeExpr* condp, const EventTests& tests);
    AstNodeExpr* addResumption(AstNodeExpr* condp, const Activation& activation);
    AstSenItem* takeEdge(EventTests& tests, AstNodeExpr*& condp, AstNodeStmt* checksp);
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
    bool noteReturn(FileLine* flp, VType type, AstNodeStmt*& stmtsp);
    void joinReturns(ReturnFrame& frame, AstNodeStmt*& stmtsp);
    AstVar* newResultVar(FileLine* flp, const std::string& name, const VType& type);
    std::vector<ReturnFrame> m_retFrames;
    int m_loopSeq = 0;  // Disambiguates internal variables
    int m_genSeq = 0;  // Disambiguates sibling generate bodies
    //! The counters in the names of variables that an expression or a subprogram needs
    std::tuple<int&, int&, int&> variableSeqs() {
        return std::tie(m_procVarSeq, m_localVarSeq, m_loopSeq);
    }
    std::string m_genSuffix;  // Suffix for names created inside a generate
    std::set<std::string> m_memberNames;  // Names of the module's own objects and instances
    const ModuleMap* m_modulesp = nullptr;  // Modules of the instantiated entities
    const PackageTable::Impl* m_packagesp = nullptr;  // Packages visible to this unit
    AstNodeModule* m_pkgp = nullptr;  // Where the signals of the package being emitted are
    //! The module of the unit that declares the instance of a package that is being emitted, null
    //! for a package that is a unit of its own
    AstNodeModule* m_packageModp = nullptr;
    std::map<const Region*, PackageScope> m_packageScopes;  // Built by packageScope
    //! An instance of a package that the unit being lowered declares. Nothing outside it can name
    //! what the package declares, and the actuals may be of the unit.
    struct InnerPackage final {
        const PackageInstance* instp;
        enum : uint8_t { WAITING, STARTED, DONE, FAILED } state = WAITING;
        PackageInfo info;
        ScopeSave scope;  // What its bodies see
    };
    std::map<const Region*, InnerPackage> m_innerPackages;
    //! Owns what VType::originp points to, such as the low bound of a formal whose actual is
    //! a slice `v(i to i + 3)`
    std::unordered_map<uint32_t, std::vector<AstNodeExpr*>> m_origins;  // By their hash
    std::unordered_set<const AstVar*> m_originVars;  // The variables in them
    std::set<const AstVar*> m_heldOrigins;  // The temporaries among them, which do not change
    std::set<const AstVar*> m_returnedLefts;  // Those with the left bound of a returned value
    //! The enumeration type behind a dtype; its literal list is built once per dtype
    mutable std::map<AstNodeDType*, VType> m_enumDtypes;
    //! The subtype that one lowering of an expression has
    struct LoweredType final {
        const AstNodeExpr* nodep;  // The value
        VType type;
    };
    using ExprTypes = std::map<uint64_t, LoweredType>;  // By the serial of the expression
    //! Those of the latest lowering of each array or record in the body being lowered, see
    //! noteSubtype. An earlier one is dropped when the next starts, as its node may be gone.
    ExprTypes m_exprTypes;
    std::set<const AstVar*> m_variables;  // Declared variables, which are not signals
    std::set<const AstVar*> m_paddedVarps;  // Variables assigned a padded string
    // Generic and port associations of an instance, where they are not the ones written: those
    // of a component in its order and with its defaults, one per element of a view port
    std::map<const Concurrent*, std::vector<PortAssoc>> m_genericAssocs;
    std::map<const Concurrent*, std::vector<PortAssoc>> m_portAssocs;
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
        elem.basep = type.basep                        ? type.basep->elementp
                     : type.kwd == VBasicDTypeKwd::BIT ? m_std.bitp
                                                       : m_std.logicp;
        elem.resolved = type.resolved;
        return elem;
    }
    VType intType(FileLine* flp) const {
        VType type;
        type.kind = VType::INT;
        type.width = 32;
        type.dtp = findBasic(flp, VBasicDTypeKwd::INT);
        type.basep = m_std.integerp;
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
    //! A double: a real constant folds at elaboration, and a real variable or signal is a double
    //! in the model. Its width is that of the double, so a resize is a no-op.
    VType realType(FileLine* flp) const {
        VType type;
        type.kind = VType::REAL;
        type.dtp = findBasic(flp, VBasicDTypeKwd::DOUBLE);
        type.width = 64;
        type.kwd = VBasicDTypeKwd::DOUBLE;
        type.basep = m_std.realp;
        type.leftValue = std::numeric_limits<double>::lowest();
        type.rightValue = std::numeric_limits<double>::max();
        return type;
    }
    VType timeType(FileLine* flp, const std::string& mark = "time") const {
        // A physical value is a 64-bit count of the step unit (femtoseconds for 'time'); 64
        // bits are needed for values like 2 sec = 2e15 fs
        VType type;
        type.kind = VType::INT;
        type.width = 64;
        type.kwd = VBasicDTypeKwd::LONGINT;
        type.dtp = findBasic(flp, VBasicDTypeKwd::LONGINT);
        type.basep = m_std.timep;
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
        type.basep = m_std.logicp;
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
            type.basep = m_std.integerp;
        } else if (basicp->keyword() == VBasicDTypeKwd::DOUBLE) {
            type.kind = VType::REAL;
            type.basep = m_std.realp;
        } else if (basicp->isRanged()) {
            // A ranged width-1 dtype is a one-element vector, not a scalar
            type.kind = VType::VECTOR;
            type.setBounds(basicp->left(), basicp->right(), basicp->ascending());
            type.signing = basicp->isNosign()
                               ? VSigning::NOSIGN
                               : (dtp->isSigned() ? VSigning::SIGNED : VSigning::UNSIGNED);
        } else {
            type.kind = basicp->keyword() == VBasicDTypeKwd::BIT ? VType::BIT : VType::LOGIC;
            type.basep = type.kind == VType::BIT ? m_std.bitp : m_std.logicp;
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
    //! Type of a lowered operand: the base type of the expression, with the bounds of the value
    VType typeOfLowered(const Expr& expr, AstNodeExpr* nodep) const;
    AstNodeExpr* typeValue(const Expr& expr, AstNodeExpr* nodep);
    void noteSubtype(const Expr& expr, AstNodeExpr*& nodep);
    AstNodeExpr* integerWidth(const Expr& expr, AstNodeExpr* nodep);
    AstNodeExpr* finiteReal(const Expr& expr, AstNodeExpr* nodep);
    BoundsRule resultRule(const Expr& call, int64_t length);
    bool ruleBounds(const Expr& call, int64_t length, VType& type);
    void resultBounds(const Expr& call, VType& type, AstNodeExpr*& nodep);
    void resultOfNull(const Expr& call, AstNodeExpr*& nodep);
    bool noted(const Expr& expr, VType& type) const;
    const VType* typeInContext(const Expr& expr, const VType* contextp, VType& own) const;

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
    //! A number of any width with this value: a negative one has its sign in all upper bits
    static V3Number wideNumber(FileLine* flp, int width, int64_t value) {
        V3Number num{flp, width, static_cast<uint32_t>(value)};
        const int last = value < 0 ? width : std::min(width, 64);
        for (int i = 32; i < last; ++i) {
            if ((value >> std::min(i, 63)) & 1) num.setBit(i, '1');
        }
        return num;
    }
    AstConst* makeIntConst(FileLine* flp, int64_t value) const {
        const VType type = intType(flp);
        V3Number num{flp, type.width, static_cast<uint32_t>(value)};
        AstConst* const constp = new AstConst{flp, num};
        constp->dtypep(type.dtp);
        return signedConst(constp);
    }
    //! A number of an integer or a physical type
    AstConst* makeNumber(FileLine* flp, const VType& type, int64_t value) const {
        return type.width > 32 ? makeTimeConst(flp, value) : makeIntConst(flp, value);
    }
    //! A folded constant of the type recorded for its name: an enumeration literal for an
    //! enumeration loop parameter, a 64-bit value for a time, an integer otherwise
    AstConst* makeNamedConst(FileLine* flp, const Object& object) const {
        const VType* const typep = object.typep();
        if (!typep) return makeIntConst(flp, object.intValue);
        if (!typep->isInt()) return makeEnumConst(flp, *typep, object.intValue);
        return makeNumber(flp, *typep, object.intValue);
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
        AstConst* const constp = new AstConst{flp, wideNumber(flp, type.width, value)};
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
        AstConst* const constp = new AstConst{flp, wideNumber(flp, type.width, value)};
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
    static bool fitsInteger(int64_t value) {
        return value >= -0x80000000LL && value <= 0x7fffffffLL;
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
    //! What a declaration stands for here, null if it is no object or literal, or not known yet
    const Object* findObject(const Declaration* declp) const;
    //! The same for a name in the source
    const Object* findObject(const Expr& name) const {
        return name.kind == Expr::NAME ? findObject(name.declp) : nullptr;
    }
    const InlineBinding* findBinding(const Expr& name) const {
        if (name.kind != Expr::NAME) return nullptr;
        const InlineEnv& env = activeEnv();
        const auto it = env.find(name.declp);
        return it == env.end() ? nullptr : &it->second;
    }
    //! Whether a name denotes an object that a body binds or that is a variable or an alias
    bool isObject(const Expr& name) const {
        if (findBinding(name)) return true;
        const Object* const objectp = findObject(name);
        return objectp && (objectp->isVariable() || objectp->isAlias());
    }
    //! A new entry for a declaration, which replaces what an earlier elaboration of it gave
    void noteBoundaryType(const AstVar* varp, const VType& type) {
        if (!type.isInVerilog()) m_designp->notInVerilog.emplace(varp, type.whyNotInVerilog());
    }
    Object& declareObject(const Declaration* declp, Object&& object) {
        if (object.typed) noteRange("'" + declp->name + "'", declp->rangeUsep, object.type);
        if (object.isVariable()) {
            m_designp->declarationps[object.varp] = declp;
            if (object.typed) noteBoundaryType(object.varp, object.type);
        }
        return m_objects[declp] = std::move(object);
    }
    void declareInteger(const Declaration* declp, int64_t value, const VType* typep) {
        Object object;
        object.kind = Object::INTEGER;
        object.intValue = value;
        object.typed = typep;
        if (typep) object.type = *typep;
        declareObject(declp, std::move(object));
    }
    void declareReal(const Declaration* declp, double value, const VType* typep = nullptr) {
        Object object;
        object.kind = Object::REAL;
        object.realValue = value;
        object.typed = typep;
        if (typep) object.type = *typep;
        declareObject(declp, std::move(object));
    }
    //! Takes the value
    void declareConstant(const Declaration* declp, AstConst* valuep, const VType* typep) {
        Object object;
        object.kind = Object::CONSTANT;
        object.valuep.reset(valuep);
        object.typed = typep;
        if (typep) object.type = *typep;
        declareObject(declp, std::move(object));
    }
    //! The value of a constant or a literal
    AstNodeExpr* constantOf(FileLine* flp, const Object& object) const {
        if (object.isInteger()) return makeNamedConst(flp, object);
        if (object.kind == Object::REAL) return makeRealConst(flp, object.realValue);
        return object.valuep->cloneTree(false);
    }
    //! The value of a physical unit used as a name, such as the `ns` of `n * ns`
    bool unitValue(const Expr& expr, int64_t& value) const;
    bool resolveType(const TypeSpec& spec, VType& out);
    VType arrayElement(const VType& base, FileLine* flp) const;
    bool resolveDeclaredType(const TypeSpec& spec, VType& out);
    static bool constrainedTwice(FileLine* flp, const std::string& what, const VType& type);
    bool resolveTypePredefined(const TypeSpec& spec, const std::string& mark, VType& out);
    bool resolveStandardType(const TypeSpec& spec, const std::string& mark, VType& out);
    bool predefinedArrayType(FileLine* flp, const std::string& mark, VType& out) const;
    //! What the mark of a type stands for here, or in another scope. Null for a type of a standard
    //! package, for anything that is no type, and for a type that is not known yet
    const VType* findType(const Declaration* declp, const ScopeSave* scopep = nullptr) const;
    //! The type that an expression names, as a subtype indication without a constraint
    static TypeSpec specOf(const Expr& mark, FileLine* flp) {
        TypeSpec spec;
        spec.flp = flp;
        spec.mark = mark.text;
        spec.declp = mark.declp;
        return spec;
    }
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
    //! Elaborate the types, aliases and objects of a declarative part in the order in which they
    //! are written, as each may need the value or the bounds of those before it (IEEE 1076-2008
    //! 14.4.2). `emitDecl` declares an object; `declared` follows each item, for the scope that
    //! the subprograms of the part see.
    template <typename T_Part>
    void elaborateInOrder(const T_Part& part, const std::function<void(const Decl&)>& emitDecl,
                          const std::function<void()>& declared) {
        std::vector<std::pair<SourcePlace, std::function<void()>>> items;
        for (const TypeDecl& type : part.types) {
            items.emplace_back(type.place.begin, [this, &type]() {
                if (deferType(type)) return;
                m_types.erase(type.declp);  // What an earlier elaboration of the part gave
                registerType(type);
            });
        }
        for (const AliasDecl& alias : part.aliases) {
            items.emplace_back(alias.place.begin, [this, &alias]() { registerAlias(alias); });
        }
        for (const Decl& decl : part.decls) {
            items.emplace_back(decl.place.begin, [&emitDecl, &decl]() { emitDecl(decl); });
        }
        std::stable_sort(items.begin(), items.end(),
                         [](const auto& a, const auto& b) { return a.first.isBefore(b.first); });
        for (const auto& item : items) {
            item.second();
            declared();
        }
    }
    using DeclSet = std::set<const Declaration*>;
    static bool specNamesAny(const TypeSpec& spec, const DeclSet& names);
    static bool typeDeclNamesAny(const TypeDecl& decl, const DeclSet& names);
    //! What this package declares, but only its body can complete
    DeclSet deferredNames() const;
    bool deferConstant(const Decl& decl);
    bool deferType(const TypeDecl& decl);
    void completeDeferred(const PackageUnit& pkg, const std::string& pubName);
    //! What the bodies of a package or package instance see
    const PackageInfo* packageOf(const Declaration& decl) const;
    bool elaborateInner(InnerPackage& package, bool report);
    void declareInnerPackages();
    const ScopeSave& packageScope(const Region* unitp) const;
    static ScopeSave scopeOfInstance(const PackageInfo& info);
    //! What the body and the declaration of a visible subprogram see
    const ScopeSave& declaredScope(const SubprogramRef& ref) const;
    //! Makes the scope of an instance of a generic package current for the designator of its
    //! alias; a const folder may use it too, as the tables are the same again afterwards
    class AliasScope final {
        Lowering& m_lowering;  // Lowering whose scope is switched
        const ScopeSave m_saved;  // Scope to return to

    public:
        AliasScope(const Lowering& lowering, const Object& alias);
        ~AliasScope();
    };
    //! A constant whose value is known only at run time, such as one initialized from a
    //! subprogram's formal: the caller declares it as a variable set on entry
    struct RuntimeConst final {
        DeclaredNames names;
        VType type;  // Resolved type
        AstNodeExpr* valuep = nullptr;  // Initial value, owned by the receiver
        FileLine* flp = nullptr;  // Source location
    };
    //! Emit a constant; a non-static value goes to `runtimeOut` when given, else is refused.
    //! `what` is the value in a message.
    void emitConstant(const DeclaredNames& names, const TypeSpec& type, const Expr* initp,
                      FileLine* flp, bool deferredOk,
                      std::vector<RuntimeConst>* runtimeOut = nullptr,
                      const char* what = "constant value");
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
    bool resolveConstantType(const TypeSpec& type, const Expr& init, FileLine* flp,
                             ConstantTypeInfo& info);
    bool checkFits(FileLine* flp, const char* what, bool fits);
    AstNodeExpr* checkRange(FileLine* flp, const char* what, const VType& type,
                            AstNodeExpr* valuep);
    void checkRange(FileLine* flp, const char* what, const VType& type, int64_t& value);
    void checkRange(FileLine* flp, const char* what, const VType& type, double& value);
    bool storeIntConstant(const DeclaredNames& names, const Expr& init, FileLine* flp,
                          const VType& constType, const char* what);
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
    bool resolveOpenType(const TypeSpec& spec, const VType* boundsp, VType& out);
    //! Resolve a generic type association such as `std_logic_vector(3 downto 0)`
    bool resolveTypeActual(const Expr& actual, VType& out);
    //! The assignment of an initial value to `varp`, or null with the reason reported
    AstNodeStmt* makeInitialAssign(AstVar* varp, const VType& type, const Expr& init);
    std::shared_ptr<V3Number> inputDefault(const VType& type, const Expr& init);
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
    //! A new variable may have the address of one that was deleted
    void forgetVar(const AstVar* varp) {
        m_designp->declarationps.erase(varp);
        m_designp->notInVerilog.erase(varp);
        m_designp->inputDefaults.erase(varp);
        m_designp->dontCareps.erase(varp);
    }
    AstVar* newInternalVar(FileLine* flp, const std::string& name, AstNodeDType* dtp);
    AstNodeDType* enumDType(FileLine* flp, const TypeDecl& decl, int width);
    bool scalarPosition(const Expr& bound, const VType& type, int& position);
    void constrainArray(FileLine* flp, VType& type, const VType& range) const;
    bool applyRange(const TypeSpec& spec, VType& type);
    void cutType(FileLine* flp, VType& type, int count) const;
    void limitSize(FileLine* flp, VType& type) const;
    //! Constrain a nested-array subtype `t(r1)(r2, ...)` by descending one level per
    //! constraint; a fresh copy, and any residual unconstrained level is rejected
    bool applyIndexConstraints(const TypeSpec& spec, VType& out, bool rangeApart = false);
    //! Apply a record subtype's per-member ranges, widening each constrained element
    bool applyMemberConstraints(const TypeSpec& spec, VType& out);
    //! Complete a record type with unconstrained members from a constant's aggregate
    bool typeOfUnused(const Expr& value, VType& type);
    bool typeAhead(const Expr& value, VType& type);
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
    bool discreteTypeRange(const Expr& rangeExpr, VType& range) const;
    bool knownRange(const Expr& name, VType& range) const;
    bool namedRange(const Expr& name, VType& range);
    bool attributeRange(const Expr& name, const VType& prefix, VType& range) const;
    //! Whether `name(...)` is a slice by a range that has a name: `v(some_range_t)`, `v(x'range)`
    static bool isNamedSlice(const Expr& expr) {
        return expr.args.size() == 1 && expr.args[0]->role == Expr::ROLE_TYPE;
    }
    //! Whether a choice is a range or a subtype, and not one value
    static bool isRange(const Expr& choice) {
        return choice.role == Expr::ROLE_TYPE || (choice.kind == Expr::SLICE && !choice.a);
    }
    bool choiceRange(const Expr& choice, const VType* typep, VType& range);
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
    std::string declarationKey(const Expr& expr) const;
    std::string subprogramKey(const SubprogramRef& ref) const;
    KnownValue valueOfBound(const VBound& bound, bool recorded) const;
    bool leavesBoundsOpen(const Declaration* markp) const;
    const Expr& plainOperand(const Expr& expr, bool converted) const;
    void takeNotedBounds(const Expr& expr, VType& type) const;
    void holdOrigins(VType& type);
    //! Type of a lowered value, with its bounds also when they are only known at run time
    VType typeOfValue(const Expr& expr, AstNodeExpr* nodep) {
        VType type = typeOfLowered(expr, nodep);
        takeNotedBounds(expr, type);
        return type;
    }
    //! The value of an integer, or the position of a discrete value, that elaboration fixes
    bool evalInt(const Expr& expr, int64_t& value) const;
    //! The same for an expression whose type is not checked
    bool evalWideInt(const Expr& expr, int64_t& value) const;
    bool evalIntName(const Expr& expr, int64_t& value) const;
    bool evalIntAttribute(const Expr& expr, int64_t& value) const;
    bool evalIntBinary(const Expr& expr, int64_t& value) const;
    //! Text of a string operand whose characters are fixed at elaboration
    bool stringOperandText(const Expr& expr, std::string& out) const;
    ExprP valueLiteral(const Expr& attr) const;
    //! Text of a string constant or string generic visible here
    bool stringConstText(const Expr& name, std::string& out) const;
    //! Evaluate a locally static real-valued expression
    bool evalReal(const Expr& expr, double& value) const;
    bool evalAnyReal(const Expr& expr, double& value) const;
    bool evalRealBound(const Expr& attr, double& value) const;
    //! A real constant visible here, with its value when `value` is given
    bool isRealConst(const Expr& name, double* value = nullptr) const;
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
    bool staticIntFold(const Expr& expr, int64_t& value);
    bool staticIntFold(const ExprP& exprp, int64_t& value) {
        return exprp && staticIntFold(*exprp, value);
    }
    //! The same for a real
    bool staticRealFold(const Expr& expr, double& value);
    void explainNotStatic(const Expr* exprp);
    AstConst* foldLowered(const Expr& expr);
    AstConst* foldEvaluated(const Expr& expr);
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
        if (AstVar* const varp = visibleVar(nameExpr)) return varp;
        const Object* const objectp = localAlias(nameExpr);
        AstNodeExpr* const aliasp = objectp ? lowerAlias(*objectp, false) : nullptr;
        AstVarRef* const refp = VN_CAST(aliasp, VarRef);
        AstVar* const varp = refp ? refp->varp() : nullptr;
        if (aliasp) aliasp->deleteTree();
        return varp;
    }

    //! The predefined functions that return the text of a value
    static bool isToStringFunction(const std::string& name) {
        return name == "to_string" || name == "to_binary_string" || name == "to_bstring"
               || name == "to_hex_string" || name == "to_hstring" || name == "to_octal_string"
               || name == "to_ostring";
    }
    //! Whether values of a type are strings, whose literals are characters
    static bool isCharacterArray(const VType& type) {
        return type.isString()
               || (type.kind == VType::ARRAY && type.elemp && type.elemp->isCharacter());
    }
    //! The type of a string of a given length: 8-bit character codes indexed from 1 up
    VType stringType(FileLine* flp, int length) const {
        VType type;
        type.kind = VType::ARRAY;
        type.elemp
            = std::make_shared<VType>(vectorType(flp, VBasicDTypeKwd::LOGIC, VSigning::NOSIGN, 8));
        type.elemp->basep = m_std.characterp;
        type.elemWidth = 8;
        type.kwd = VBasicDTypeKwd::LOGIC;
        type.signing = VSigning::NOSIGN;
        type.setBounds(1, length, true);
        type.width = 8 * length;
        type.dtp = findVectorWidth(flp, VBasicDTypeKwd::LOGIC, VSigning::NOSIGN, type.width);
        type.basep = m_std.stringp;
        type.indexLeft = VBound{1};
        return type;
    }
    //! A string whose length its value gives
    VType openStringType(FileLine* flp) const {
        VType type = stringType(flp, 0);
        type.dtp = nullptr;
        return type;
    }
    //! Signing a vector mark denotes: that of numeric_std and fixed_pkg, or a VHDL array
    static VSigning vectorSigning(const std::string& mark) {
        if (mark == "signed" || mark == "u_signed" || mark == "sfixed" || mark == "u_sfixed") {
            return VSigning::SIGNED;
        }
        if (mark == "unsigned" || mark == "u_unsigned" || isFixedMark(mark)) {
            return VSigning::UNSIGNED;
        }
        return VSigning::NOSIGN;
    }
    //! The type a vector mark names, without an index range
    static VType unconstrainedVectorType(const Declaration* markp) {
        const std::string& mark = standardMark(markp);
        VType type;
        type.kind = VType::VECTOR;
        type.kwd = mark == "bit_vector" ? VBasicDTypeKwd::BIT : VBasicDTypeKwd::LOGIC;
        type.signing = vectorSigning(mark);
        type.width = 0;
        type.basep = markp->typep;
        type.resolved = isResolvedMark(mark);
        if (isFixedMark(mark)) type.indexLeft = VBound{std::numeric_limits<int32_t>::min()};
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
    AstNodeExpr* lowerIntrinsic(const Expr& expr);
    AstNodeExpr* lowerIntrinsicStdMatch(const Expr& expr);
    bool resultSize(const Expr& call, std::size_t formal, int64_t& size);
    AstNodeExpr* lowerIntrinsicResize(const Expr& expr);
    //! Fixed-point types of ieee.fixed_pkg (V3VhdlNativeLowerFixed.cpp)
    bool fixedPointKnown(FileLine* flp, const VType& type);
    static bool isFixedType(const VType& type) {
        return type.kind == VType::VECTOR && isFixedType(type.basep);
    }
    static bool isFixedType(const TypeDef* typep) {
        return typep && !typep->flp
               && (typep->name == "unresolved_sfixed" || typep->name == "unresolved_ufixed");
    }
    static bool isFixedFunction(const Expr& expr);
    VType fixedType(FileLine* flp, bool isSigned, int left, int right) const;
    AstNodeExpr* noteFixed(const Expr& expr, AstNodeExpr* nodep, const VType& type);
    AstNodeExpr* fixedAlign(FileLine* flp, AstNodeExpr* valuep, const VType& type, int high,
                            int low);
    AstNodeExpr* fixedSel(FileLine* flp, AstNodeExpr* fromp, int lsb, int width);
    AstNodeExpr* fixedResize(FileLine* flp, AstNodeExpr* argp, const VType& at, int left,
                             int right, bool saturate, bool round);
    struct BinaryOperands;
    bool fixedResult(const Expr& expr, bool mayBeNull, VType& type);
    AstNodeExpr* lowerFixedBinary(const Expr& expr, const Expr& lhs, const Expr& rhs);
    AstNodeExpr* lowerFixedUnary(FileLine* flp, const Expr& expr, AstNodeExpr* operandp,
                                 const VType& type);
    AstNodeExpr* lowerFixedCall(const Expr& expr);
    static constexpr int FIXED_GUARD_BITS = 3;  // fixed_pkg's fixed_guard_bits
    AstNodeExpr* fixedConstFromReal(FileLine* flp, double real, const VType& type, bool saturate,
                                    bool round, int guard);
    AstNodeExpr* fixedFromRealValue(FileLine* flp, AstNodeExpr* realp, const VType& type,
                                    bool saturate, bool round, int guard);
    //! Whether an operand is a real, static or not
    AstNodeExpr* lowerIntrinsicFind(FileLine* flp, const std::string& fn,
                                    const std::vector<ExprP>& argsp);
    AstNodeExpr* makeMinMax(FileLine* flp, AstNodeExpr* lhsp, AstNodeExpr* rhsp, bool maximum);
    AstNodeExpr* lowerArrayMinMax(const Expr& array, bool maximum);
    AstNodeExpr* lowerIntrinsicMinMax(const Expr& expr, const std::string& fn,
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
        return isVectorMark(name) || name == "integer" || name == "natural" || name == "positive"
               || isTimeMark(name);
    }

    bool isPaddedString(const AstNodeExpr* valuep) const;
    AstAssign* newVariableAssign(FileLine* flp, AstNodeExpr* lhsp, AstNodeExpr* rhsp);
    AstNodeExpr* lowerExpr(const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerExprKind(const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerCharLiteral(FileLine* flp, const Expr& expr, const VType& type);
    AstNodeExpr* lowerStringLiteral(FileLine* flp, const Expr& expr, const VType& type);
    AstNodeExpr* makeNow(FileLine* flp);
    //! Report a name that nothing visible declares
    AstNodeExpr* unknownName(const Expr& expr) const;
    AstNodeExpr* lowerName(FileLine* flp, const Expr& expr);
    AstNodeExpr* lowerQualification(FileLine* flp, const Expr& expr);
    AstNodeExpr* lowerUnary(FileLine* flp, const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerCall(FileLine* flp, const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerTypeConversion(FileLine* flp, const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerToString(FileLine* flp, const Expr& expr, const std::string& name);
    AstNodeExpr* lowerRealElement(const Expr& expr, const VType& type);
    AstNodeExpr* lowerRealPartsEqual(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp,
                                     const VType& type);
    AstNodeExpr* lowerOthersAssociation(FileLine* flp, const Expr& expr, const VType& type);
    //! Lowered operands of a binary expression with their resolved VHDL types
    struct BinaryOperands final {
        AstNodeExpr* lp = nullptr;  // Lowered left operand
        AstNodeExpr* rp = nullptr;  // Lowered right operand
        VType lt;  // Resolved type of the left operand
        VType rt;  // Resolved type of the right operand
    };
    //! Whether what is lowered may never run, as in an inlined body, so that a static value that
    //! is an error only counts if it does
    bool mayNotRun() const {
        return m_modp && m_materializeLocals && !m_evaluating
               && (m_maybeDead || !m_inlineFrames.empty());
    }
    static bool staticInteger(AstNodeExpr* nodep, int64_t& value);
    static bool operandMayBeKnown(const Expr& expr, const AstNodeExpr* nodep);
    static bool staticOperand(const Expr& expr, AstNodeExpr* nodep, int64_t& value);
    int64_t overflowed(FileLine* flp);
    AstNodeExpr* staticOperation(FileLine* flp, const std::string& op, int64_t lhs, int64_t rhs,
                                 BinaryOperands& ops);
    AstNodeExpr* foldRealRelation(FileLine* flp, const Expr& expr, const std::string& op);
    bool lowerBinaryOperands(const Expr& expr, BinaryOperands& ops);
    AstNodeExpr* lowerMatchingRelation(FileLine* flp, const Expr& expr, const std::string& op,
                                       BinaryOperands& ops);
    static VSigning numberSigning(const Declaration& declaration, std::size_t formal);
    void readAsNumber(const Expr& call, std::size_t formal, AstNodeExpr*& nodep,
                      VType& type) const;
    void readAsNumbers(const Expr& call, BinaryOperands& ops) const;
    AstNodeExpr* makeComparison(FileLine* flp, const std::string& op, AstNodeExpr* lp,
                                AstNodeExpr* rp, bool sign) const;
    AstNodeExpr* compareNumbers(FileLine* flp, const Expr& expr, const std::string& cmpOp,
                                BinaryOperands& ops);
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
    AstNodeExpr* lowerBinary(const Expr& expr);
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
    static bool skipsOperand(const Expr& expr);
    AstNodeExpr* lowerShortCircuit(const Expr& expr);
    //! Lexicographic ordering of two VHDL arrays; consumes the operands
    AstNodeExpr* lowerArrayRelation(FileLine* flp, const std::string& cmpOp, const VType& lt,
                                    const VType& rt, AstNodeExpr*& lp, AstNodeExpr*& rp,
                                    AstNodeDType* bitDtp);
    AstNodeExpr* lowerConversion(const Expr& expr, const VType* contextp);
    AstNodeExpr* lowerIntegerFunction(const Expr& expr, const VType* contextp);
    //! `real(x)`: an integer converted to a double, or a real itself
    AstNodeExpr* lowerRealConversion(const Expr& expr);
    AstNodeExpr* convertNumber(FileLine* flp, AstNodeExpr* valuep, VType::Kind kind);
    AstNodeExpr* roundNumber(FileLine* flp, AstNodeExpr* realp, const VType& type);
    //! A call of an ieee.math_real function on doubles, from isMathRealFunction
    AstNodeExpr* lowerMathCall(const Expr& expr);
    //! An operator with a real operand, on doubles
    AstNodeExpr* lowerRealBinary(FileLine* flp, const std::string& op, BinaryOperands& ops);
    //! The constant, or the variable of an evaluated body, that the name of a part begins with.
    //! Finding the part and reading it must not take a copy of it all.
    struct WholeValue final {
        AstVar* standInp = nullptr;  // What the lowered name refers to in its place, if any
        std::shared_ptr<EvalVar> evalp;  // The variable
        std::shared_ptr<AstConst> objectp;  // The value of the constant
        const AstConst* boundp = nullptr;  // The value of a formal or a local constant
        WholeValue() = default;
        ~WholeValue();
        const AstConst* valuep() const {
            return evalp ? evalp->valuep : objectp ? objectp.get() : boundp;
        }
        AstNodeExpr* standIn(FileLine* flp);
        VL_UNCOPYABLE(WholeValue);
    };
    //! Where a part is
    struct PartPlace final {
        int lsb = 0;
        int width = 0;
        bool real = false;  // It holds the bits of a real
    };
    static bool findPart(const AstNodeExpr* nodep, const WholeValue& whole, PartPlace& place);
    AstNodeExpr* readPart(const Expr& name, AstNodeExpr* nodep, const WholeValue& whole);
    AstNodeExpr* lowerDesignator(const Expr& expr, bool write, WholeValue* wholep = nullptr);
    AstNodeExpr* lowerSel(const Expr& expr, AstNodeExpr* basep, const VType& baseType,
                          const CheckBounds* withinp = nullptr);
    AstNodeExpr* lowerSliceOf(const Expr& expr, AstNodeExpr* basep, const VType& baseType,
                              const VType& range);
    AstNodeExpr* lowerIndexChain(const Expr& expr, AstNodeExpr* basep, const VType& baseType,
                                 const CheckBounds* withinp);
    AstNodeExpr* lowerDynamicSlice(const Expr& expr, AstNodeExpr* basep, const VType& baseType,
                                   const CheckBounds* withinp);
    bool sliceRange(const Expr& expr, const VType& baseType, VType& range);
    bool hasOwnDirection(const Expr& object) const;
    AstNodeExpr* sliceOf(FileLine* flp, AstNodeExpr* basep, const VType& baseType,
                         const VType& range);

    AstNodeStmt* lowerCase(const Stmt& stmt);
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
    AstVar* visibleVar(const Expr& name) const;
    //! Whether a name is an alias of a part of an object, not of a whole one
    bool isPartAlias(const Expr& name);
    //! A read of the signal, or of the part of one, that a name in a sensitivity list denotes
    AstNodeExpr* lowerSignalName(const Expr& name);
    bool needsSequentialWaits(const Process& process);
    //! What a statement list does over time, in the procedures it calls too
    struct TimedStmts final {
        std::set<const SubprogramDecl*> seen;  // Stops at a recursive procedure
        int calls = 0;  // Nesting of the calls being followed
        DeclSet loopVars;  // Parameters of the loops, whose values are not known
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
        // The timing audit reports it, except for a memory with a port on each of two clocks
        varp->fileline()->modifyWarnOff(V3ErrorCode::MULTIDRIVENPROC, true);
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
        const int m_serial;  // See ScopeSave

    public:
        explicit LocalPart(Lowering& lowering)
            : m_lowering{lowering}
            , m_guard{lowering}
            , m_serial{++lowering.m_partSeq} {
            m_lowering.m_localParts.emplace_back();
            m_lowering.m_localParts.back().serial = m_serial;
        }
        ~LocalPart() { m_lowering.m_localParts.pop_back(); }
        //! Where the part is in m_localParts, for the subprograms it declares
        int index() const { return static_cast<int>(m_lowering.m_localParts.size()) - 1; }
        //! The part's subprograms see what it has declared so far (IEEE 1076-2008 12.2)
        void declared() {
            m_lowering.m_localParts.back() = m_lowering.saveScope();
            m_lowering.m_localParts.back().serial = m_serial;
        }
    };
    void emitProcessDecls(LocalPart& part, const Process& process);
    bool loopRange(const Stmt& stmt, VType& range);
    AstNodeStmt* lowerFor(const Stmt& stmt);
    AstNodeStmt* lowerForRuntime(const Stmt& stmt, bool up, AstNodeExpr* initp,
                                 AstNodeExpr* boundp);
    AstNodeStmt* lowerForUnrolled(const Stmt& stmt, const VType& range);
    static bool dependsOn(const Expr& expr, const DeclSet& names);
    bool needsStatic(const Expr& expr, const DeclSet& names, bool inReport,
                     std::set<const SubprogramDecl*>& seen) const;
    bool needsStatic(const SubprogramDecl& decl, std::set<const SubprogramDecl*>& seen) const;
    bool needsStatic(const std::vector<StmtP>& stmts, DeclSet& names, bool inFunction,
                     std::set<const SubprogramDecl*>& seen) const;
    bool loopsAtRunTime(const Stmt& stmt) const;
    //! Append the format text of one part of a report message; false when the part has
    //! no modelled text, with `failp` set to where the refusal points
    bool appendReportText(const Expr& expr, std::string& fmt, AstNodeExpr*& argsp,
                          FileLine*& failp);
    static bool isToStringCall(const Expr& expr);
    bool realTextFormat(const Expr& expr, std::string& format, int64_t& unit);
    bool staticRealText(const Expr& expr, std::string& text);
    bool appendRealText(const Expr& expr, std::string& fmt, AstNodeExpr*& argsp);
    //! Append the text of a message part fixed at elaboration; false when the part is
    //! not a string, and reported when it is one the frontend cannot print
    bool appendStaticReportText(const Expr& expr, std::string& fmt);
    //! The text of a name fixed at elaboration: a string constant or generic, or a
    //! character constant
    bool staticReportNameText(const Expr& name, std::string& text) const;
    AstDisplay* reportDisplay(FileLine* flp, VDisplayType type, const Expr* messagep,
                              const char* fallback);
    //! The display type a report or an assert of this severity prints with
    static VDisplayType severityDisplayType(Stmt::Severity severity);
    VType severityType(FileLine* flp) const { return predefinedEnum(flp, m_std.severityp); }
    bool predefinedEnum(FileLine* flp, const std::string& mark, VType& out) const;
    VType predefinedEnum(FileLine* flp, const TypeDef* typep) const;
    AstNodeStmt* reportBody(FileLine* flp, Stmt::Severity severity, const Expr* severityExprp,
                            const Expr* messagep, const char* fallback);
    AstNodeStmt* lowerReport(const Stmt& stmt);
    //! std.textio (V3VhdlNativeLowerTextio.cpp)
    static bool isTextioProcedure(const std::string& name);
    AstVar* textioVar(FileLine* flp, const char* role, AstNodeDType* dtp);
    AstVar* textioObject(const Expr& expr, VType::Kind kind, FileLine* flp);
    bool appendWriteValue(const Expr& expr, std::string& fmt, AstNodeExpr*& argsp, int field,
                          bool left);
    bool appendLineText(const Expr& expr, std::string& fmt, AstNodeExpr*& argsp, int field,
                        bool left);
    AstNodeExpr* timeText(FileLine* flp, AstNodeExpr* valuep, int64_t unit,
                          const std::string& unitName);
    AstNodeExpr* lowerTimeWrite(const Expr& call);
    AstNodeStmt* lowerTextioCall(const Stmt& stmt, const Expr& call);
    AstNodeStmt* lowerFileWrite(const Stmt& stmt, const Expr& call);
    AstNodeStmt* lowerTextWrite(const Stmt& stmt, const Expr& call, const std::string& conversion);
    AstNodeStmt* lowerWriteline(const Stmt& stmt, const Expr& call, bool tee);
    AstNodeStmt* lowerDeallocate(const Stmt& stmt, const Expr& call);
    AstNodeStmt* makeClearLine(FileLine* flp, AstVar* linep);
    AstNodeStmt* lowerReadline(const Stmt& stmt, const Expr& call);
    class LineReader;
    void addInitial(AstNodeModule* modp, FileLine* flp, AstNodeStmt* stmtsp, const AstVar* ownp);
    static FileLine* quietLine(const AstVar* varp);
    static FileLine* quietComparison(FileLine* flp);
    static FileLine* orderingLine(FileLine* flp, const Expr& expr);
    static int digitBits(const std::string& name);
    AstNodeStmt* lowerTextRead(const Stmt& stmt, const Expr& call, int bits);
    bool readsText(const std::vector<StmtP>& stmts) const;
    std::unordered_map<const AstVar*, AstVar*> m_fileNameps;  // Names of the open files
    AstVar* fileNameVar(FileLine* flp, const AstVar* filevarp);
    AstNodeStmt* failRun(FileLine* flp, const std::string& fmt, AstNodeExpr* argsp);
    AstNodeStmt* makeFileClose(FileLine* flp, AstVar* filevarp);
    AstNodeStmt* makeFileClosed(FileLine* flp, AstVar* filevarp);
    AstNodeStmt* lowerFileOpenClose(const Stmt& stmt, const Expr& call, bool open);
    AstNodeStmt* makeFileOpen(FileLine* flp, AstVar* filevarp, const Expr& nameExpr,
                              const Expr* modep, const Expr* statusp = nullptr,
                              bool isCall = false);
    AstNodeStmt* assignTo(FileLine* flp, const Expr& place, AstNodeExpr* valuep);
    bool fileOpenMode(const Expr* modep, char& mode);
    AstNodeExpr* lowerEndfile(const Expr& expr);
    //! A failing assertion reports, and `severity failure` ends the run
    AstNodeStmt* lowerAssert(const Stmt& stmt);
    AstNodeStmt* assertBody(FileLine* flp, const Expr& condition, const Expr* messagep,
                            Stmt::Severity severity, const Expr* severityExprp);
    AstNodeStmt* makeDeltaWait(FileLine* flp);
    AstNodeStmt* lowerDelay(const Expr& expr, FileLine* flp, bool zeroIsDelta = false);
    static void collectExprNames(const Expr& expr, DeclSet& names);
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
    bool mayBeDontCare(const Expr& expr, const AstNodeExpr* nodep) const;
    bool passesDontCare(const AstNodeExpr* nodep) const;
    AstNodeExpr* takeMetavalues(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp,
                                bool numbers) const;
    AstNodeExpr* unlessApart(AstNodeExpr* apartp, AstNodeExpr* resultp, bool negated) const;
    AstNodeExpr* identical(FileLine* flp, AstNodeExpr* lp, AstNodeExpr* rp, bool negated) const;
    bool orderKnown(const Expr& expr, const AstNodeExpr* nodep) const;
    bool isPattern(const Expr& expr, const AstNodeExpr* nodep) const;
    bool dontCares(const Expr& expr, AstNodeExpr* nodep, AstNodeExpr*& maskp,
                   AstNodeExpr*& unknownp);
    AstNodeExpr* lowerMatching(const Expr& expr, AstNodeExpr* lp, AstNodeExpr* rp,
                               const VType& type);
    //! Type information resolved for an attribute prefix
    struct AttrTypeInfo final {
        VType resolved;  // Type of the prefix when it names an object
        VType predefined;  // Predefined type when the prefix names one, e.g. integer
        const VType* typep = nullptr;  // Type the attribute applies to, null when unknown
        bool typeMark = false;  // The prefix names a type, not an object
    };
    bool typeOfCall(const Expr& call, VType& out);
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
    AstNodeExpr* lineAttribute(FileLine* flp, const std::string& attribute, const Expr& line);
    AstNodeExpr* lineElement(const Expr& expr, AstNodeExpr* linep);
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
        bool part = false;  // It is a part of the array, not the value of each element
    };
    static void sortSegments(std::vector<AggregateSegment>& segments);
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
    AstNodeExpr* lowerSelectedExpr(const Expr& expr);
    const VType* typeOfName(const Expr& expr) const;
    AstNodeExpr* elementOffset(FileLine* flp, AstNodeExpr* indexp, const VType& arrayType);
    bool dynamicSliceType(const Expr& slice, const VType& baseType, VType& out) const;
    const Expr& indexedPrefix(const Expr& expr) const;
    bool lowerSkippedBounds(const Expr& outer, const Expr& prefix);
    bool typeOfDesignator(const Expr& expr, VType& out) const;
    bool prefixHasEffect(const Expr& prefix) const;
    bool typeOfPrefix(const Expr& prefix, VType& out) const;
    AstNodeExpr* lowerAlias(const Object& alias, bool write, WholeValue* wholep = nullptr);
    void registerAlias(const AliasDecl& alias);
    void checkAlias(const AliasDecl& alias, const VType& type, const VType& object);
    AstNodeExpr* lowerAlternatives(const Concurrent& conc, const VType& type);
    void emitConcurrent(const Concurrent& conc);
    void emitGenerateFor(const Concurrent& stmt);
    void emitLocalDecls(LocalPart& part, const LocalDecls& items, const char* prefix);
    //! Values of a block's generic actuals, evaluated in the enclosing scope
    using GenericValues = std::map<const Declaration*, int64_t>;
    bool bindBlockGenericActuals(const Concurrent& conc, GenericValues& values);
    //! Declare a block's generics in its scope, taking unassociated ones from their defaults
    bool declareBlockGenerics(const Concurrent& conc, const GenericValues& values);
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
    static bool isUnknownConst(AstNodeExpr* valuep);
    static void warnNeverHighZ(FileLine* flp);
    //! The constants of a choice list. Ranges wider than can be expanded go to `wideOut`
    //! when it is given, and are refused otherwise.
    bool lowerChoiceConsts(const std::vector<ExprP>& choices, const AstNodeExpr* selectorp,
                           const VType& selType, std::vector<AstConst*>& cops,
                           WideRanges* wideOut = nullptr);
    //! Find the choices of a std_logic case that the two-state model can never select
    //! (m_deadChoices), over all of its choice lists
    bool classifyChoices(const std::vector<const std::vector<ExprP>*>& arms, const Expr& selector,
                         AstNodeExpr* selectorp, const VType& selType, ChoiceCover& covered);
    template <typename T_Arms>
    static std::vector<const std::vector<ExprP>*> armsOf(const T_Arms& items) {
        std::vector<const std::vector<ExprP>*> arms;
        for (const auto& item : items) arms.push_back(&item.first);
        return arms;
    }
    int chosenArm(FileLine* flp, const Expr& selector,
                  const std::vector<const std::vector<ExprP>*>& arms);
    //! A case alternative none of whose choices can be selected
    bool deadArm(const std::vector<ExprP>& choices) const;
    std::set<uint64_t> m_deadChoices;  // By serial
    //! Whether a choice list holds a range wider than can be expanded
    bool choiceListWide(const std::vector<ExprP>& choices, const VType& selType);
    bool selectedRange(const Expr& choice, const VType& selType, VType& range);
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
        if (type.resolved) return true;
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
    //! Whether a value in an array aggregate has the type of that, not of its elements
    static bool isArrayPart(const Expr& value) { return value.role == Expr::ROLE_PART; }
    bool associatedLength(const Expr& value, int64_t& length);
    bool aggregateRange(const Expr& agg, const VType& type, VType& range);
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
    void addStatementSignals(const Stmt& stmt, std::vector<AstNodeExpr*>& signalps);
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
    void noteRange(const std::string& what, FileLine* usep, const VType& type) const;
    //! Note a construct of the module that may simulate unlike the synthesized logic
    //! False if a comment in the source disables it there
    bool auditNote(FileLine* flp, V3ErrorCode code, const std::string& message) const {
        if (flp->warnIsOff(code)) return false;
        m_designp->auditNotes.push_back({m_modp, code, flp, message});
        return true;
    }
    //! The signals of a sensitivity list. False if one is refused
    bool lowerSensitivity(const Process& process, std::vector<AstNodeExpr*>& signalps);
    void noteMissing(FileLine* flp, const std::vector<AstVar*>& missingps, bool concurrent);
    //! Decide what a process is, a register, a latch, logic or a simulation, and emit it so
    void emitActivation(Activation& activation);
    struct ActivationEmitter;
    void registerSubprograms(const std::vector<SubprogramDecl>& decls, int frame, int part = -1);
    static std::vector<std::pair<const FormalDecl*, const DeclaredName*>>
    formalSlots(const SubprogramDecl& sub);
    bool actualType(const Expr& expr, VType& out) const;
    bool formalType(const TypeSpec& spec, VType& out, const ScopeSave* scopep = nullptr) const;
    //! The type of a standard package with this name, without bounds if it is an array
    bool openStandardType(FileLine* flp, const Declaration* markp, VType& out) const;
    bool openStandardMark(FileLine* flp, const Declaration* markp, const std::string& mark,
                          VType& out) const;
    //! The type of the values of a base type, without the bounds that a subtype has. Null for a
    //! type that is not supported or not known.
    bool openType(FileLine* flp, const TypeDef* typep, VType& out) const;
    bool lengthConforms(const VType& target, const Expr& value, const char* what) const;
    AstNodeExpr* lowerValue(const Expr& value, const VType& target, const char* what,
                            bool dead = false);
    void checkLength(const VType& target, const Expr& value, const AstNodeExpr* valuep,
                     const char* what) const;
    static bool sameShape(const VType& target, const VType& value);
    SubprogramDecl::Behaviour behaviourOf(const SubprogramRef& ref) const;
    //! A subprogram without its frame or scope, which its text does not depend on. The instances
    //! of a generic package share their declarations.
    using SubprogramText = std::pair<const SubprogramDecl*, const Region*>;
    static SubprogramText textOf(const SubprogramRef& ref) { return {ref.declp, ref.unitp}; }
    mutable std::map<SubprogramText, SubprogramDecl::Behaviour> m_behaviours;
    //! The objects that a part of an expression or a call reads and changes, apart from constants
    //! and what is declared within the call
    struct Effects final {
        using Objects = std::set<const Declaration*, DeclarationLess>;  // For a message
        Objects readps;
        Objects writeps;
        const Declaration* unknownp = nullptr;  // A call whose body is not known, if any
        bool partial = false;  // Those of a caller are missing
        void add(const Effects& that) {
            readps.insert(that.readps.begin(), that.readps.end());
            writeps.insert(that.writeps.begin(), that.writeps.end());
            if (that.unknownp) unknownp = that.unknownp;
            partial |= that.partial;
        }
        bool empty() const { return readps.empty() && writeps.empty() && !unknownp; }
        const Declaration* conflict(const Effects& that) const;
    };
    mutable std::map<SubprogramText, Effects> m_effects;
    //! The subprogram that a statement or expression is written in
    struct Caller final {
        SubprogramRef ref;
        const Caller* outerp;  // What calls it, null for what is being lowered
    };
    void addCall(const Expr& call, const Caller* callerp, Effects& effects) const;
    void addEffects(const Expr& expr, const Caller* callerp, Effects& effects) const;
    void addEffects(const std::vector<StmtP>& stmts, const Caller& caller, Effects& effects) const;
    static void addTarget(const Expr& target, Effects& effects);
    Effects noteOperands(const Expr& expr) const;
    void noteOperands(const Stmt& stmt) const;
    SubprogramRef calledRef(const Declaration& decl, const ScopeSave* scopep = nullptr) const;
    SubprogramRef calledRef(const Expr& call) const;
    void noteNested(const std::vector<SubprogramDecl>& decls);
    const SubprogramDecl* calledDecl(const Expr& call) const;
    bool hasBody(const Expr& call, const SubprogramRef& ref) const;
    const Expr& instantiated(const Expr& expr) const;
    //! Whether an expression calls a function of a standard package or a predefined one
    static bool callsStandard(const Expr& expr) {
        return expr.kind == Expr::CALL && expr.declp && expr.declp->targetp()->standard;
    }
    //! The actual of a formal, by the position of that, or null if it has its default
    static const Expr* actualOf(const Expr& call, std::size_t formal);
    //! The package of the function or operator that an expression calls, if that is a standard one
    static const std::string& standardPackage(const Expr& expr) {
        UASSERT_OBJ(expr.declp, expr.flp, "Operation without a declaration");
        return expr.declp->targetp()->package;
    }
    //! Bind a name of the callee, over an enclosing name of the same spelling it hides
    void bindName(InlineEnv& env, const Declaration* declp, InlineBinding&& binding) const;
    //! The formals hide what the scope of the declaration calls by their names, so a value
    //! known only at run time is not mistaken for a constant (IEEE 1076-2008 12.3)
    void captureBaseFor(const SubprogramRef& ref, ScopeSave& base, InlineEnv& env);
    AstNodeExpr* inlineBinding(const Expr& name, const InlineBinding& binding, bool write) const;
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
        PartPlace part;
        VType type;  // Type of the part
        bool isWhole() const {
            return evalp && !part.real && !part.lsb && part.width == evalp->valuep->width();
        }
    };
    //! The variables that the formals of mode out and inout of an evaluated procedure stand for
    using EvalBacks = std::vector<std::pair<std::shared_ptr<EvalVar>, EvalPlace>>;
    bool bindSubprogramFormals(const Expr& call, const SubprogramDecl& sub, const ScopeSave& base,
                               InlineEnv& env, Copies* copiesp, EvalBacks* backsp);
    AstNodeExpr* lowerFunctionCall(const Expr& call);
    void noteCallType(const Expr& call, AstNodeExpr* resultp, const VType& type) {
        m_exprTypes[call.serial] = LoweredType{resultp, type};
    }
    AstNodeExpr* holdInTemp(FileLine* flp, const std::string& name, AstNodeExpr* valuep);
    AstNodeExpr* forManyReads(AstNodeExpr* valuep);
    bool m_onlyFolds = false;  // The code is dropped once it is known whether it is static

    //! While one exists, what is lowered only runs where a condition holds, or where it does not
    class CheckGuard final {
        friend class Lowering;
        Lowering& m_lowering;  // Lowering whose state is restored
        const AstNodeExpr* const m_condp;  // The condition
        const bool m_holds;  // Whether it has to hold
        const CheckGuard* const m_outerp;  // The one around this one

    public:
        CheckGuard(Lowering& lowering, const AstNodeExpr* condp, bool holds)
            : m_lowering{lowering}
            , m_condp{condp}
            , m_holds{holds}
            , m_outerp{lowering.m_checkGuardp} {
            m_lowering.m_checkGuardp = this;
        }
        ~CheckGuard() { m_lowering.m_checkGuardp = m_outerp; }
        VL_UNCOPYABLE(CheckGuard);
    };
    const CheckGuard* m_checkGuardp = nullptr;  // The innermost one
    std::map<std::string, std::size_t> m_checkSites;  // Of the process being lowered, by key
    std::string m_checkPlace;  // The generate statements around what is lowered, for a message
    void enterCheckPlace(const std::string& label);
    bool canCheck() const;
    bool checksIndex() const;
    const AstNode* afterChecks(const AstNode* nodesp) const;
    bool onlyChecks(const AstNode* nodesp) const;
    std::unordered_map<const AstNode*, AstIf*> refsOfChecks(AstNode* nodesp) const;
    bool m_forCheck = false;  // Lowering an expression that only a check needs
    //! A value that holdForCheck keeps, with the variable that stands for it
    struct CheckValue final {
        std::unique_ptr<AstVar, NodeDeleter> varp;
        std::unique_ptr<AstNodeExpr, NodeDeleter> valuep;
    };
    std::unordered_map<const AstVar*, CheckValue> m_checkValues;  // By that variable
    AstNodeExpr* lowerForCheck(const Expr& expr, const VType* contextp);
    AstNodeExpr* holdForCheck(AstNodeExpr* valuep);
    AstNodeStmt* computeHeld(AstNode* nodesp,
                             std::unordered_map<const AstVar*, AstVar*>& varps) const;
    //! The statements with which a check computes what it reads
    struct CheckOperands final {
        Design& m_design;  // Owns the variables
        AstNodeStmt* m_stmtsp = nullptr;  // Assigns them
        AstNodeExpr* hold(const AstNodeExpr* exprp);
        CheckBounds hold(const CheckBounds& bounds);
    };
    bool hasChecks(AstNode* nodesp) const;
    bool guardChecks(AstNode* nodesp, const AstNodeExpr* condp, bool holds) const;
    AstNodeStmt* guardLater(const AstNodeExpr* condp, AstNode* laterp);
    void addDependentChecks(AstNode* nodesp, std::unordered_set<AstIf*>& checkps) const;
    void markChecks(AstNodeStmt*& stmtsp);
    void addCheck(FileLine* flp, const std::string& text, const std::string& what,
                  AstNodeExpr* badp, const std::vector<AstNodeExpr*>& valueps,
                  const CheckOperands& operands);
    CheckBounds boundsOf(FileLine* flp, const VType& type) const;
    void checkIndex(FileLine* flp, const AstNodeExpr* indexp, const VType& type,
                    const CheckBounds* withinp = nullptr);
    void checkSlice(FileLine* flp, const CheckBounds& slice, const VType& type,
                    const CheckBounds* withinp = nullptr);
    void checkSliceAt(FileLine* flp, const AstNodeExpr* rightp, int64_t length, bool ascending,
                      const VType& type, const CheckBounds* withinp = nullptr);
    bool checkSkipped(const Expr& outer, const Expr& prefix, const VType& type,
                      CheckBounds& bounds);
    void checkResize(FileLine* flp, const AstNodeExpr* valuep, const VType& target);
    void resolveChecks(const EventTest& test, AstNode* nodesp, const AstNodeExpr* eventp,
                       const AstNodeExpr* levelp);
    void settleChecks(AstNode* nodesp, const std::function<bool(const AstNode*)>& mayRerun = {});
    AstNodeExpr* lowerExternalName(const Expr& expr);
    const Object* localAlias(const Expr& name) const;
    AstNodeExpr* evaluate(const Expr& call, const SubprogramRef& ref, InlineEnv& env,
                          const ScopeSave& base);
    AstConst* evalConst(FileLine* flp, AstNodeExpr* valuep);
    bool evalTest(const Expr& cond, bool& value);
    bool evalFormal(const Expr& actual, InlineBinding& binding, PortMode mode, EvalPlace&& place,
                    const WholeValue& whole, EvalBacks& backs);
    const Expr* evalBase(const Expr& name, EvalPlace& place) const;
    AstNodeExpr* evalPlace(const Expr& target, EvalPlace& place, WholeValue& whole);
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
    AstNodeStmt* expandSubprogram(const Expr& callExpr, const SubprogramRef& ref, InlineEnv& env,
                                  ScopeSave& base, FnExpansion* fnp);
    bool changesObjects(const AstNodeStmt* stmtsp) const;
    AstNodeStmt* runBody(const Expr& call, const SubprogramRef& ref, InlineEnv& env,
                         ScopeSave& base, AstNodeStmt* prologsp, Copies& copies, FnExpansion* fnp);
    void settleResult(const Expr& call, FnExpansion& fn, AstNodeStmt*& stmtsp);
    AstNodeExpr* returnValue(const Stmt& stmt, VType& type);
    AstNodeStmt* lowerReturn(const Stmt& stmt);
    //! A body being run or expanded: its scope and its bindings, which are deleted at the end
    class BodyScope final {
        Lowering& m_lowering;  // Lowering that runs the body
        const SubprogramDecl& m_subp;  // The subprogram
        InlineEnv& m_env;  // Its bindings
        InlineEnv* const m_outerEnvp;  // Those of the caller
        const ScopeSave m_outer;  // The scope of the caller
        ExprTypes m_outerTypes;  // A recursive body lowers the expressions of this one again
        std::vector<AheadValue> m_outerAhead;  // Values that the caller lowered ahead
        bool m_entered = false;  // See entered()

    public:
        BodyScope(Lowering& lowering, FileLine* flp, const SubprogramRef& ref, InlineEnv& env,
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
    //! Whether an index range comes from elsewhere, such as the actual of a port
    bool leavesRangeOpen(const TypeSpec& spec) const;
    //! Fold a static expression to a constant, or null when one operand is not static
    static AstConst* foldStatic(AstNodeExpr* exprp);
    explicit Lowering(AstNetlist* rootp, const PackageTable::Impl* packagesp = nullptr,
                      const ModuleMap* modulesp = nullptr, Design* designp = nullptr)
        : m_rootp{rootp}
        , m_std{*designp->standard}
        , m_modulesp{modulesp}
        , m_packagesp{packagesp}
        , m_designp{designp} {}
    ~Lowering() {
        for (const auto& pair : m_origins) {
            for (AstNodeExpr* const originp : pair.second) originp->deleteTree();
        }
    }
    VL_UNCOPYABLE(Lowering);

    bool emit(const EntityUnit& entity, const Architecture& arch, AstModule* modp,
              const GenericBindings* bindingsp = nullptr,
              const PortBoundsMap* portBoundsp = nullptr);
    AstNode* lowerInstance(const Concurrent& conc);
    AstModule* lowerForVerilog(const Concurrent& conc, const EntityUnit& entity) {
        AstModule* const modp
            = specializeInstance(conc, entity, m_modulesp->at(entity.name), PortBoundsMap{});
        freeInstanceBindings();
        if (modp) m_designp->instantiated.insert(entity.name);
        return modp;
    }
    //! The generic map of an instance of an entity or a package
    struct GenericMap final {
        FileLine* flp;  // Of the instance
        std::string what;  // The entity or package, for a message
        const std::vector<GenericDecl>& generics;
        const std::vector<GenericDecl>* componentp;  // The generics of the component, if any
        const std::vector<PortAssoc>& assocs;
        const std::vector<SubprogramActual>& subprogramActuals;
    };
    //! One generic, as seen from a generic map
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
        std::vector<std::pair<std::unique_ptr<Concurrent>, Object>> conversions;
    };

    bool emitPrelude(const EntityUnit& entity, const Architecture& arch,
                     const GenericBindings* bindingsp);
    void emitEntityDecls(const EntityUnit& entity);
    void emitPorts(const EntityUnit& entity, const PortBoundsMap* portBoundsp);
    //! Declare a view port: the record as an internal signal and one port per element
    void emitViewPort(const EntityUnit& entity, const PortDecl& port, int& pinNum);
    //! The view a port declares
    bool findPortView(const PortDecl& port, VType& objType, ViewInfo& view);
    //! The record type and the element directions of a view, or of an alias of one
    bool findView(const TypeSpec& mark, bool converse, VType& out) const;
    //! Replace the associations of view ports by one association per element
    bool bindConvertedPort(InstancePortBind& ctx, AstVar* portp, const PortAssoc& assoc,
                           const VType& portType, AstNodeExpr*& actualp);
    bool expandViewAssocs(const Concurrent& conc, const EntityUnit* entityp);
    const std::vector<PortAssoc>& instanceAssocs(const Concurrent& conc) const;
    //! Name what an instance of a component associates by position or leaves to a default
    void mapComponentAssocs(const Concurrent& conc);
    //! See what the actual of an association sees where it is written
    void emitArchitectureDecls(const Architecture& arch);

    const Architecture* selectInstanceArchitecture(const Concurrent& conc,
                                                   const EntityUnit& entity);
    static void freeGenericBindings(GenericBindings& bindings);
    bool bindTypeGeneric(const PortAssoc& assoc, const std::string& folded,
                         GenericBindings& bindings);
    bool bindGenericSubprograms(FileLine* flp, const GenericDecl& gen, const GenericDecl* likep,
                                const std::vector<SubprogramActual>& actuals);
    bool bindVerilogValue(const PortAssoc& assoc, VType declared, GenericBinding& binding);
    bool bindValueGeneric(const GenericMap& map, const InstanceGeneric& item,
                          const PortAssoc& assoc, GenericBindings& bindings);
    bool bindOneGeneric(const GenericMap& map, const InstanceGeneric& item,
                        const PortAssoc* assocp, GenericBindings& bindings);
    bool bindGenerics(const GenericMap& map, GenericBindings& bindings);
    bool bindInstanceGenerics(const Concurrent& conc, const EntityUnit& entity,
                              GenericBindings& bindings);

    AstModule* newForeignModule(const Concurrent& conc);
    Design::Foreign::Generic foreignValue(FileLine* flp, const std::string& name,
                                          const Object& object) const;
    bool bindForeignGenerics(const Concurrent& conc,
                             std::map<std::string, Design::Foreign::Generic>& values);
    bool lookupInstanceModule(const Concurrent& conc, AstModule*& modp,
                              const EntityUnit*& entityp);
    bool checkComponentConformance(const Concurrent& conc, const EntityUnit& entity);
    bool selectInstanceArchitecture(const Concurrent& conc, const EntityUnit* entityp,
                                    AstModule*& modp);
    bool specializeInstancePorts(const Concurrent& conc, const EntityUnit* entityp,
                                 AstModule*& modp, PortBoundsMap& portBounds);
    static std::vector<AstVar*> instancePorts(const AstModule* modp);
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
    bool bindInstancePort(InstancePortBind& ctx, AstVar* portp, AstPin*& pinsp);

    void emitPackage(const PackageUnit& pkg, const Region& region, PackageTable::Impl& table,
                     const GenericBindings* bindingsp = nullptr,
                     const std::string& instanceName = {});
    AstNodeModule* packageModule(const PackageUnit& pkg, const std::string& pubName);
    void emitPackageConstant(const PackageUnit& pkg, const Decl& decl, const std::string& pubName);
    void emitPackageSignal(const PackageUnit& pkg, const Decl& decl, const std::string& pubName);
    PackageInfo publishedInfo();
    //! What one instance of a generic package consists of
    struct PackageParts final {
        const PackageUnit* specp = nullptr;
        const PackageUnit* bodyp = nullptr;
        GenericBindings bindings;

        PackageParts() = default;
        ~PackageParts() { freeGenericBindings(bindings); }
        VL_UNCOPYABLE(PackageParts);
    };
    bool bindPackage(const PackageInstance& inst, PackageParts& parts);
    void emitInstance(const PackageInstance& inst, PackageParts& parts, PackageTable::Impl& table);
    void instantiatePackage(const PackageInstance& inst, PackageTable::Impl& table) {
        PackageParts parts;
        if (bindPackage(inst, parts)) emitInstance(inst, parts, table);
    }
};

// Helpers shared by the lowering translation units
bool constValue(const AstConst& constant, int64_t& value);
bool roundReal(double real, int64_t& value);
bool negativeLiteral(const Expr& expr, int64_t& value);
bool integerSign(const std::string& op, int64_t operand, int64_t& value);
bool integerOperation(const std::string& op, int64_t lhs, int64_t rhs, int64_t& value);
//! A function of ieee.math_real that this frontend folds and lowers on doubles
bool isMathRealFunction(const std::string& name);
bool aggregateHasOthers(const Expr& expr);
VType cloneArrayChain(const VType& type);
V3Number realBits(FileLine* flp, double value);
std::string stringTextOfConst(AstConst* constp);
std::string logicTextOfConst(const AstConst* constp);
bool astHasZ(const AstNode* nodep);
const Expr* findWeak(const Expr& value, bool named = false);
bool refuseWeak(const Expr& value);
bool hasMetavalues(const VType& type);
AstConst* makeStartValue(FileLine* flp, const VType& type);
void errorCaseCoverage(FileLine* flp, const char* what);
bool canReport(const AstNode* nodesp);
bool selectedBits(const AstVarRef* refp, int& lsb, int& width);
//! The signals that some path through a process without a clock leaves as they are
std::unordered_set<const AstVar*> latchedSignals(const AstNodeProcedure* procedurep);
bool isUnconstrainedMark(const std::string& mark);
//! Whether a base type is std_ulogic, boolean or bit
bool isLogicType(const TypeDef* typep);
bool isBooleanType(const TypeDef* typep);
bool isBitType(const TypeDef* typep);
bool unconstrainedVectorSpec(const TypeSpec& spec);
//! Whether `func` holds for a part of an expression whose bits reach its value unchanged. Only an
//! operation that selects, joins, extends or moves bits passes on those of an operand. Anything
//! else, such as a comparison, is a part itself. Nothing else tells where a 'Z' or '-' goes.
template <typename T_Func>
bool passesOn(AstNode* nodep, const T_Func& func) {
    if (const AstCond* const condp = VN_CAST(nodep, Cond)) {
        return passesOn(condp->thenp(), func) || passesOn(condp->elsep(), func);
    }
    if (const AstConcat* const concatp = VN_CAST(nodep, Concat)) {
        return passesOn(concatp->lhsp(), func) || passesOn(concatp->rhsp(), func);
    }
    if (VN_IS(nodep, Sel) || VN_IS(nodep, Replicate) || VN_IS(nodep, Cast) || VN_IS(nodep, Extend)
        || VN_IS(nodep, ExtendS) || VN_IS(nodep, Signed) || VN_IS(nodep, Unsigned)
        || VN_IS(nodep, ShiftL) || VN_IS(nodep, ShiftR) || VN_IS(nodep, ShiftRS)) {
        return passesOn(nodep->op1p(), func);  // The others are a position or a count
    }
    return func(nodep);
}
template <typename T_Func>
bool passesOn(const AstNode* nodep, const T_Func& func) {
    return passesOn(const_cast<AstNode*>(nodep), func);
}
void clearBits(AstNodeExpr* exprp, char value);
AstNodeExpr* maskOf(const AstNodeExpr* nodep, char value,
                    const std::unordered_map<const AstVar*, AstVar*>& maskps);
bool isBuiltinGenericMark(const std::string& mark);

}  // namespace vhdlnative
#endif  // Guard
