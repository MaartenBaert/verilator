// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend lowering: shared value types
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
#ifndef VERILATOR_V3VHDLNATIVETYPES_H_
#define VERILATOR_V3VHDLNATIVETYPES_H_

#include "config_build.h"
#include "verilatedos.h"

#include "V3Ast.h"
#include "V3VhdlNativeBind.h"
#include "V3VhdlNativeLower.h"

#include <climits>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace vhdlnative {

class VType;
struct ViewInfo;

//! A real in a key: a decimal one may stand for several values
std::string exactText(double value);
using VTypeP = std::shared_ptr<VType>;

//! One record element: its bit offset from the least significant bit of the record
struct VField final {
    std::string name;  // Folded
    int offset = 0;  // Bit offset of the element
    int width = 1;  // Bit width of the element
    VTypeP type;  // Subtype of the element
};

//! A list of names shared between copies of a VType, so copying a type stays O(1) and a
//! name lookup is a hash lookup however many names the list holds. The list is built
//! before any lookup and never written, so its name index is built once and shared too.
template <typename T>
class VSharedList final {
    using Vect = std::vector<T>;
    using NameIndex = std::unordered_map<std::string, int>;
    struct Impl final {
        Vect vect;
        mutable NameIndex index;  // Name -> first position, built by ensureIndex
        mutable bool indexed = false;
        static std::string keyOf(const VField& field) { return field.name; }
        static std::string keyOf(const std::string& name) { return name; }
        void ensureIndex() const {
            if (indexed) return;
            index.clear();
            index.reserve(vect.size());
            for (std::size_t position = 0; position < vect.size(); ++position) {
                index.emplace(keyOf(vect[position]), static_cast<int>(position));
            }
            indexed = true;
        }
    };
    std::shared_ptr<Impl> m_implp;  // Null for an empty list

public:
    VSharedList() = default;
    VSharedList(const VSharedList&) = default;
    VSharedList& operator=(const VSharedList&) = default;
    //! Take over a list the caller built
    void assign(Vect values) {
        if (values.empty()) {
            m_implp.reset();
        } else {
            m_implp = std::make_shared<Impl>();
            m_implp->vect = std::move(values);
        }
    }
    //! The list for in-place editing, detached from any other owner
    Vect& mutate() {
        if (!m_implp) {
            m_implp = std::make_shared<Impl>();
        } else if (m_implp.use_count() > 1) {
            m_implp = std::make_shared<Impl>(*m_implp);
        }
        m_implp->indexed = false;
        return m_implp->vect;
    }
    //! Position of the element named `key`, or -1. Identifiers are stored folded, and a
    //! character literal's name keeps its case, so an exact key is what the caller passes.
    int find(const std::string& key) const {
        if (!m_implp) return -1;
        m_implp->ensureIndex();
        const auto found = m_implp->index.find(key);
        return found == m_implp->index.end() ? -1 : found->second;
    }
    std::size_t size() const { return data().size(); }
    bool empty() const { return data().empty(); }
    const T& operator[](std::size_t index) const { return data()[index]; }
    //! The elements, shared with every copy and empty when none wrote any. Callers keep
    //! the reference (and any iterator) for as long as they read, not across a mutate()
    const Vect& data() const {
        static const Vect kEmpty;
        return m_implp ? m_implp->vect : kEmpty;
    }
};

//! A bound of an index range, or an index: a number, or a distance from a value that is only known
//! at run time
class VBound final {
    int64_t m_offset;  // The number, or the distance
    AstNodeExpr* m_originp;  // Null for a number

public:
    explicit VBound(int64_t offset, AstNodeExpr* originp = nullptr)
        : m_offset{offset}
        , m_originp{originp} {}
    int64_t offset() const { return m_offset; }
    AstNodeExpr* originp() const { return m_originp; }
    VBound plus(int64_t distance) const { return VBound{m_offset + distance, m_originp}; }
};

//! Maximum width of an object or a value: that of a vector in Verilog, see V3Width. Nobody has
//! shown that every pass is right for anything larger.
static constexpr int MAX_TYPE_WIDTH = 1 << 28;

//! VHDL type as it survives into the committed AST
class VType final {
    int m_left = 0;  // Index range left bound, counted from m_originp unless that is null
    int m_right = 0;  // Index range right bound
    bool m_runtimeBounds = false;  // The bounds are only known at run time
    bool m_eitherDirection = false;  // `ascending` is only known at run time too
    bool m_varies = false;  // Elaboration only knows the longest length, see setVarying
    AstNodeExpr* m_originp = nullptr;  // What run time bounds are counted from

public:
    enum Kind : uint8_t {
        LOGIC,
        BIT,
        BOOLEAN,
        INT,
        VECTOR,
        ARRAY,
        RECORD,
        ENUM,
        REAL,
        FILE,
        LINE
    } kind = LOGIC;
    AstNodeDType* dtp = nullptr;  // AST data type of the committed type
    int width = 1;  // Bit width of the type
    VBasicDTypeKwd kwd = VBasicDTypeKwd::LOGIC;  // Keyword of the basic AST data type
    VSigning signing = VSigning::UNSIGNED;  // Signedness of the basic AST data type
    const TypeDef* basep = nullptr;  // Its base type; null if only the packed form is known
    bool resolved = false;  // The subtype of a standard package has a resolution function
    bool ascending = false;  // Index range is `to`, not `downto`
    // Array: the left bound and direction of its index subtype, which an aggregate or a
    // concatenation takes (IEEE 1076-2008 9.3.3.3, 9.2.5)
    VBound indexLeft{0};
    bool indexAscending = true;
    // Array: the standard function whose source gives these bounds, where a netlist has others
    const Declaration* boundsOfp = nullptr;
    bool furtherIndex = false;  // ARRAY: holds the second or a later index of the array around it
    bool unconstrainedBase = false;  // ARRAY: the base type's index range is open, as in `<>`
    // A bit, boolean, character or std_logic subtype has a range constraint: its bounds, as
    // positions in the type. A real one has static bounds, `leftValue` and `rightValue`.
    bool scalarRange = false;
    int intLow = 0;  // INTEGER subtype bounds
    int intHigh = 0;  // Upper bound of the INTEGER subtype
    // Scalar T'left as the model encodes it, where an object with no initializer starts
    // (IEEE 1076-2008 6.4.2.3, 6.4.2.4). A double holds every 32-bit integer exactly.
    double leftValue = 0;
    double rightValue = 0;  // REAL and physical: T'right
    VTypeP elemp;  // ARRAY: element type
    VTypeP indexp;  // ARRAY: index type, null for an integer; the bounds are positions in it
    int elemWidth = 1;  // ARRAY: width of one element
    VSharedList<VField> fields;  // RECORD: most significant element first
    VSharedList<std::string> literals;  // ENUM: literal names in declaration order
    // A mode view declaration: the record is this type and viewp says how each element is driven
    std::shared_ptr<const ViewInfo> viewp;

    //! Set the index range. It counts from `originp` unless that is null.
    void setBounds(int64_t left, int64_t right, bool newAscending,
                   AstNodeExpr* originp = nullptr) {
        m_left = static_cast<int>(left);
        m_right = static_cast<int>(right);
        ascending = newAscending;
        m_originp = originp;
        m_runtimeBounds = originp != nullptr;
        m_eitherDirection = false;
        m_varies = false;
        boundsOfp = nullptr;
    }
    //! The index range of so many elements from a left bound on
    void setBounds(const VBound& left, bool newAscending, int64_t count) {
        setBounds(left.offset(), left.offset() + (newAscending ? count - 1 : 1 - count),
                  newAscending, left.originp());
    }
    //! An index range of which only the length is known, and the direction unless `either`
    void setLength(int64_t count, bool newAscending, bool either = false) {
        setBounds(VBound{newAscending ? 0 : count - 1}, newAscending, count);
        m_runtimeBounds = true;
        m_eitherDirection = either;
    }
    //! The index range of a string whose length is only known at run time, of at most `longest`
    //! characters. The value has the room for these, with the characters first, and NUL in the
    //! places after the last one. It ascends from `left`, or is not known at all if that is null.
    //! Nothing takes the longest length for the length: numbers are only to be had from room().
    void setVarying(int64_t longest, const VBound* leftp) {
        setBounds(leftp ? *leftp : VBound{1}, true, longest);
        m_runtimeBounds = true;
        m_eitherDirection = !leftp;
        m_varies = true;
    }
    bool varies() const { return m_varies; }
    //! The type of all the room that a string of varying length has
    VType room() const {
        VType type = *this;
        type.setBounds(m_left, m_right, ascending);
        return type;
    }
    void takeBounds(const VType& other) {
        m_left = other.m_left;
        m_right = other.m_right;
        ascending = other.ascending;
        m_originp = other.m_originp;
        m_runtimeBounds = other.m_runtimeBounds;
        m_eitherDirection = other.m_eitherDirection;
        m_varies = other.m_varies;
        boundsOfp = other.boundsOfp;
    }
    bool sameBounds(const VType& other) const {
        return m_left == other.m_left && m_right == other.m_right && m_originp == other.m_originp
               && ascending == other.ascending && m_runtimeBounds == other.m_runtimeBounds
               && m_varies == other.m_varies;
    }
    //! The same bounds, which are `shift` more if they count from `originp`
    void rebase(AstNodeExpr* originp, int64_t shift) {
        setBounds(m_left + shift, m_right + shift, ascending, originp);
    }
    //! The same bounds in the opposite direction
    void reverseBounds() {
        std::swap(m_left, m_right);
        ascending = !ascending;
    }
    //! Whether elaboration fixes the bounds. Only then they are numbers.
    bool hasStaticBounds() const { return !m_runtimeBounds; }
    //! Whether every bound is a number, or a number from a known origin
    bool hasBounds() const { return !m_runtimeBounds || m_originp; }
    //! Whether elaboration fixes the direction
    bool hasDirection() const { return !m_eitherDirection; }
    //! Whether the bounds of the type or of a part of it count from a run-time value
    bool countsFromOrigin() const {
        const std::vector<VField>& elements = fields.data();
        return m_originp || (elemp && elemp->countsFromOrigin())
               || std::any_of(elements.begin(), elements.end(), [](const VField& field) {
                      return field.type && field.type->countsFromOrigin();
                  });
    }
    //! The value that the bounds count from, null if they are numbers
    AstNodeExpr* originp() const { return m_originp; }
    //! T'left of an array, or of a discrete or physical type; the latter needs 64 bits
    int64_t staticLeft() const {
        UASSERT(hasStaticBounds(), "Bounds that are only known at run time used as numbers");
        return isPhysical() ? toCount(leftValue) : m_left;
    }
    int64_t staticRight() const {
        UASSERT(hasStaticBounds(), "Bounds that are only known at run time used as numbers");
        return isPhysical() ? toCount(rightValue) : m_right;
    }
    //! T'low, which is above T'high in a null range (IEEE 1076-2008 5.2.1)
    int64_t staticLow() const { return ascending ? staticLeft() : staticRight(); }
    int64_t staticHigh() const { return ascending ? staticRight() : staticLeft(); }
    VBound left() const { return boundAt(m_left); }
    VBound right() const { return boundAt(m_right); }
    VBound low() const { return boundAt(ascending ? m_left : m_right); }
    VBound high() const { return boundAt(ascending ? m_right : m_left); }
    //! The index of the element at a position from the left
    VBound indexAt(int64_t position) const {
        return left().plus(ascending ? position : -position);
    }

    //! Position of the element or literal `name`, or -1. The list builds its name index
    //! once and shares it between every copy, so a lookup costs a hash lookup.
    int indexOf(const std::string& name) const {
        if (kind == RECORD) return fields.find(name);
        if (kind == ENUM) return literals.find(name);
        return -1;
    }
    bool declares(const std::string& name) const { return indexOf(name) >= 0; }

    bool isVector() const { return kind == VECTOR || kind == ARRAY; }
    bool isInt() const { return kind == INT; }
    bool isBoolean() const { return basep && basep->isPredefined("boolean"); }
    bool isCharacter() const { return basep && basep->isPredefined("character"); }
    bool isString() const { return basep && basep->isPredefined("string"); }
    //! A physical type, which is modelled as a 64-bit count of its step unit
    bool isPhysical() const { return kind == INT && kwd == VBasicDTypeKwd::LONGINT; }
    static int64_t toCount(double value) {
        // The largest count is not a double, and rounds up to one that is out of range
        return value >= 9223372036854775807.0 ? std::numeric_limits<int64_t>::max()
                                              : static_cast<int64_t>(value);
    }
    bool isSigned() const { return signing == VSigning::SIGNED; }
    //! A VHDL array type, as opposed to a numeric_std unsigned/signed vector
    bool isVhdlArray() const {
        return kind == ARRAY || (kind == VECTOR && signing == VSigning::NOSIGN);
    }
    //! A predefined 1-D array type such as std_logic_vector or bit_vector (or a
    //! user-declared array of a one-bit element, which compares the same way)
    bool isPredefinedVector() const {
        return (kind == VECTOR && signing == VSigning::NOSIGN)
               || (kind == ARRAY && signing == VSigning::NOSIGN && elemWidth == 1);
    }
    //! Number of values in the index range. An ascending one that ends below its start (or a
    //! descending one that ends above it) has none: IEEE 1076-2008 5.2.1 calls it a null range
    int64_t rangeLength() const {
        UASSERT(!m_varies, "The longest length of a string used as its length");
        return places();
    }
    //! Number of elements of an array, or 1 for a scalar
    int length() const {
        return isVector() ? static_cast<int>(std::min<int64_t>(rangeLength(), INT_MAX)) : 1;
    }
    //! Set the width to so many bits, or to one more than a value can have. A type may be larger
    //! than that as long as nothing has it, so only limitSize reports it.
    void setWidth(int64_t bits) {
        width = static_cast<int>(std::min<int64_t>(bits, MAX_TYPE_WIDTH + 1));
    }
    //! Set the width of an array from those of its elements and its index range
    void setArrayWidth() { setWidth(elemWidth * places()); }
    //! Give the elements of a record their places, the first one most significant, and set its
    //! width
    void layOutFields() {
        int64_t bits = 0;
        std::vector<VField>& elements = fields.mutate();
        for (auto it = elements.rbegin(); it != elements.rend(); ++it) {
            it->offset = static_cast<int>(bits);
            bits += it->width;
        }
        setWidth(bits);
    }
    bool isTooLarge() const { return width > MAX_TYPE_WIDTH; }
    //! Whether an object may have this type: every array in it has an index range
    bool isConstrained() const {
        if (kind == RECORD) {
            const std::vector<VField>& elements = fields.data();
            return std::all_of(elements.begin(), elements.end(),
                               [](const VField& field) { return field.type->isConstrained(); });
        }
        return !isVector() || (dtp && (!elemp || elemp->isConstrained()));
    }
    //! Whether Verilog has such a type too, with the same values, sign, number of bits and index
    //! range. This decides what crosses the boundary, see V3VhdlLink::checkTypes.
    bool isInVerilog() const {
        switch (kind) {
        case LOGIC:
        case BIT:
        case BOOLEAN:
        case REAL: return true;
        case INT: return !isPhysical();
        case VECTOR: return !isCharacter() && hasStaticBounds() && !isNull();
        default: return false;
        }
    }
    //! The type for a message
    std::string describe() const {
        if (basep && !basep->name.empty()) return "type '" + basep->name + "'";
        return kind == RECORD ? "a record type"
               : kind == ENUM ? "an enumeration type"
                              : "an array type";
    }
    //! What to say about an object that Verilog wants to use, if it has no such type
    std::string whyNotInVerilog() const {
        if (isNull()) {
            return "has no elements, so Verilog cannot use it; leave a port without elements open";
        }
        return "is of " + describe()
               + ", which Verilog cannot use; connect a signal of type std_logic, std_ulogic or "
                 "bit"
                 " or a vector of these, or of type boolean or real or an integer type";
    }
    //! An array without bits: its range is null (IEEE 1076-2008 5.3.2.2), or that of its element
    bool isNull() const { return isVector() && !width && isConstrained(); }
    //! Everything that code may take from a subtype, as text: two that differ in anything, at any
    //! depth, have another one. For the keys of what depends on a type.
    std::string keyText() const {
        std::string out = cvtToHex(basep);
        const auto add = [&out](int64_t value) { out += ':' + std::to_string(value); };
        for (const int value : {static_cast<int>(kind), width, static_cast<int>(kwd),
                                static_cast<int>(signing), int(resolved)}) {
            add(value);
        }
        if (kind != RECORD) {
            for (const int value :
                 {m_left, m_right, int(ascending), int(m_runtimeBounds), int(m_eitherDirection),
                  int(m_varies), int(indexLeft.offset()), int(indexAscending),
                  int(unconstrainedBase), int(dtp != nullptr)}) {
                add(value);
            }
            out += '@' + cvtToHex(m_originp);
        }
        if (!isVector() && kind != RECORD) {
            for (const int value : {int(scalarRange), intLow, intHigh}) add(value);
            out += ' ' + exactText(leftValue) + ' ' + exactText(rightValue);
        }
        for (const VTypeP& partp : {elemp, indexp}) {
            out += partp ? '[' + partp->keyText() + ']' : "[]";
        }
        for (const VField& field : fields.data()) out += '(' + field.type->keyText() + ')';
        if (viewp) out += cvtToHex(viewp.get());
        return out;
    }
    //! Only keep the bounds, at any depth, that another type of the same base has too. False if a
    //! length is not the same.
    bool joinBounds(const VType& other) {
        if (width != other.width || fields.size() != other.fields.size()) return false;
        const auto join = [](VTypeP& partp, const VTypeP& otherp) {
            if (!partp || !otherp || partp->keyText() == otherp->keyText()) return true;
            VType part = *partp;
            if (!part.joinBounds(*otherp)) return false;
            partp = std::make_shared<VType>(part);
            return true;
        };
        if (!join(elemp, other.elemp)) return false;
        for (std::size_t i = 0; i < fields.size(); ++i) {
            if (!join(fields.mutate()[i].type, other.fields[i].type)) return false;
        }
        if (isVector() && !sameBounds(other)) {
            setLength(length(), ascending,
                      ascending != other.ascending || m_eitherDirection
                          || other.m_eitherDirection);
        }
        return true;
    }
    //! Bit offset of a declared array index from the least significant element;
    //! the right bound is the least significant element in either direction
    int indexOffset(const VBound& index) const {
        UASSERT(hasBounds() && index.originp() == m_originp, "Index that counts from elsewhere");
        const int64_t distance = m_right - index.offset();
        return static_cast<int>(ascending ? distance : -distance);
    }
    //! Whether an index that counts from the same origin is in the range
    bool holds(const VBound& index) const {
        const int offset = indexOffset(index);
        return offset >= 0 && offset < rangeLength();
    }

private:
    int64_t places() const {
        const int64_t distance = static_cast<int64_t>(m_right) - m_left;
        return std::max<int64_t>((ascending ? distance : -distance) + 1, 0);
    }
    VBound boundAt(int64_t offset) const {
        UASSERT(hasBounds(), "Bounds of which only the length is known");
        return VBound{offset, m_originp};
    }
};

//! An interface view of a record: one leaf for each scalar-mode element, however deep it is
//! nested in views of records and arrays of records. A leaf is a port of its own.
struct ViewInfo final {
    //! One step from the viewed object to a leaf: a record element or an array index
    struct Step final {
        std::string name;  // Folded element name; unused for an index
        bool isIndex = false;
        int64_t index = 0;
    };
    struct Leaf final {
        std::vector<Step> path;  // From the viewed object down to the leaf
        VDirection dir;  // Direction seen from the entity that declares the port
        int offset = 0;  // Bit offset of the leaf in the viewed object
        int width = 1;  // Bit width of the leaf
        AstNodeDType* dtp = nullptr;  // Data type of the leaf, null when it is unconstrained
        VTypeP type;  // Of the leaf
    };
    std::vector<Leaf> leaves;  // In the order the view declares them
    //! The view seen from the other end of the connection
    ViewInfo converse() const {
        ViewInfo out = *this;
        for (Leaf& leaf : out.leaves) {
            if (leaf.dir.isInput()) {
                leaf.dir = VDirection::OUTPUT;
            } else if (leaf.dir.isOutput()) {
                leaf.dir = VDirection::INPUT;
            }
        }
        return out;
    }
};

//! What the image of a value adds to its digits: the primary unit of a physical type, or the
//! resolution limit for a time (IEEE 1076-2008 5.7)
std::string unitSuffix(const VType& type);
//! Code of a control character named by an enumeration literal of the predefined
//! `character` type (IEEE 1076-2008 16.3), or -1 when the lower-cased name is not one
int controlCharacterCode(const std::string& name);
//! The image of a character: its literal, or the name of a control character
std::string characterImage(int code);
//! Of a type with positions, which can be an index or a selector
bool isDiscrete(const VType& type);
int scalarValue(const VType& type, int position);

}  // namespace vhdlnative
#endif  // Guard
