// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Self-contained VHDL frontend: tokens and syntax tree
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
// Frontend interface types shared by the native VHDL stages:
//   lexer (V3VhdlNativeLexer.cpp) -> parser (V3VhdlNativeParse.cpp) ->
//   elaboration and lowering (V3VhdlNativeLower.cpp).
//
//*************************************************************************

#ifndef VERILATOR_V3VHDLNATIVEAST_H_
#define VERILATOR_V3VHDLNATIVEAST_H_

#include "config_build.h"
#include "verilatedos.h"

#include "V3FileLine.h"
#include "V3VhdlNative.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vhdlnative {

//######################################################################
// Tokens and lexer

//! Map one VHDL logic value character to the 2-state model: '0', '1', 'x', 'z', or 0
char vhdlLogicBit(char c);

//! The VHDL reserved words, IEEE 1076-2008 15.10
bool isReservedWord(const std::string& folded);

//! While one exists, the frontend evaluates something only to learn about it, and reports nothing:
//! this code may never run, and the code that is made for it reports what is wrong. What was
//! learned does not count if the evaluation failed.
class Speculation final {
    static int s_depth;  // Speculations that are active
    static int s_failures;  // Errors that the active ones did not report
    static int s_serial;  // Number of the last one
    static int s_innermost;  // Number of the innermost active one, 0 if there is none
    const int m_outerFailures = s_failures;  // Those before this one
    const int m_outer = s_innermost;  // The one around it, 0 if there is none

public:
    Speculation() {
        ++s_depth;
        s_innermost = ++s_serial;
    }
    ~Speculation() {
        --s_depth;
        s_innermost = m_outer;
        s_failures = m_outerFailures;
    }
    VL_UNCOPYABLE(Speculation);
    static bool active() { return s_depth > 0; }
    bool failed() const { return s_failures != m_outerFailures; }
    //! Tells which speculation something is part of. It must not change what is older.
    static int innermost() { return s_innermost; }
    //! Errors so far, for code that takes another path after one
    static int errorCount() { return V3Error::errorCount() + s_failures; }
    //! Drop the message that is being built if a speculation is active
    static void filterMessage() VL_REQUIRES(V3Error::s().m_mutex) {
        if (!active()) return;
        V3Error::s().errorSuppressed(true);
        if (V3Error::s().errorCode().hardError()) ++s_failures;
    }
};

// All messages of the frontend except fatal ones pass the filter
#undef v3warnCode
#define v3warnCode(code, msg) \
    v3errorEnd(v3errorBuildMessage( \
        (V3Error::v3errorPrep(code), vhdlnative::Speculation::filterMessage()), msg))

//! Report a language construct outside the implemented subset at its source location
void unsupportedError(FileLine* flp, const std::string& what);
//! Tell that these statements of PSL are skipped
void warnSkippedPsl(const std::vector<FileLine*>& flps);

struct Token final {
    enum Kind : uint8_t { ID, INT, REAL, CHAR, BITS, STRING, SYM, END } kind = END;
    // ID: folded identifier. SYM: operator. INT/REAL: spelling. STRING/BITS: the characters
    std::string text;
    std::string spelling;  // ID: identifier as written
    char sym = 0;  // SYM: first character
    int64_t intValue = 0;  // INT
    double realValue = 0;  // REAL
    char charValue = 0;  // CHAR
    FileLine* flp = nullptr;  // Source location
};

class Lexer final {
    const std::string m_filename;  // File being lexed
    const std::string m_text;  // File contents
    size_t m_pos = 0;  // Current offset
    int m_line = 1;  // Current line number
    size_t m_lineStart = 0;  // Offset of the current line's first character
    bool m_prevEndsDesignator = false;  // Last token can precede an attribute/qualification mark
    bool m_prevId = false;  // The last token was an identifier: `mark'(` needs one
    std::string m_prevText;  // The last identifier, to tell a mark from a keyword
    int m_translateOff = 0;  // Comment pragma translate_off regions still open
    int m_regionLine = 0;  // Line where the outermost of these starts
    std::set<int>
        m_lintOffs;  // Codes of the warnings that a comment `verilator lint_off` disables

    FileLine* newFileLine() const {
        FileLine* const flp = new FileLine{m_filename};
        flp->lineno(m_line);
        const int column = static_cast<int>(m_pos - m_lineStart) + 1;
        flp->column(column, column);
        flp->applyIgnores();  // Respect .vlt lint waivers
        for (const int code : m_lintOffs) flp->warnOff(static_cast<V3ErrorCode::en>(code), true);
        return flp;
    }
    char peek(size_t ahead) const {
        return m_pos + ahead < m_text.size() ? m_text[m_pos + ahead] : '\0';
    }
    static bool isIdStart(char c) {
        return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
    }
    static bool isIdChar(char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
    }
    static bool decimalValue(const std::string& digits, int64_t& out);

    void skipSpace();
    Token lexSymbol(FileLine* flp);
    Token lexBits(FileLine* flp, const std::string& base, int length = -1);
    int pragmaDirection(size_t start, size_t end) const;  // Comment pragma in a source span
    void notePragma(int direction, int lineno);
    void noteLint(size_t start, size_t end);  // A comment that disables or enables a warning
    Token scanToken();  // One token, translate_off regions included
    Token nextRaw();  // One token, before the designator-context update
    void skipDigits();  // Consume a run of digits and underscores
    bool consumeExponent();  // Consume an exponent with digits, if present
    Token lexIdentifier(FileLine* flp);
    Token lexExtendedIdentifier(FileLine* flp);
    Token lexNumber(FileLine* flp);
    Token lexIntegerLiteral(FileLine* flp, const std::string& first);
    Token lexBasedLiteral(FileLine* flp, const std::string& first);
    Token makeRealToken(FileLine* flp, size_t start);
    Token lexCharOrMark(FileLine* flp);
    Token lexStringLiteral(FileLine* flp);

public:
    Lexer(std::string filename, std::string text)
        : m_filename{std::move(filename)}
        , m_text{std::move(text)} {}
    ~Lexer() = default;

    //! Save/restore point for one-token lookahead
    struct State final {
        size_t pos;  // Offset of the next character
        int line;  // Current line number
        size_t lineStart;  // Offset of the current line's first character
        bool prevEndsDesignator;  // Last token can precede an attribute/qualification mark
        bool prevId;  // The last token was an identifier
        std::string prevText;  // The last identifier, to tell a mark from a keyword
        int translateOff;  // Comment pragma translate_off regions still open
        int regionLine;  // Line where the outermost of these starts
        std::set<int> lintOffs;  // Codes of the warnings that a comment disables
    };
    State state() const {
        return {m_pos,     m_line,     m_lineStart,    m_prevEndsDesignator,
                m_prevId,  m_prevText, m_translateOff, m_regionLine,
                m_lintOffs};
    }
    void restore(const State& st) {
        m_pos = st.pos;
        m_line = st.line;
        m_lineStart = st.lineStart;
        m_prevEndsDesignator = st.prevEndsDesignator;
        m_prevId = st.prevId;
        m_prevText = st.prevText;
        m_translateOff = st.translateOff;
        m_regionLine = st.regionLine;
        m_lintOffs = st.lintOffs;
    }

    Token next();
};

//######################################################################
// Frontend syntax tree

//! Where a node stands in the source: the number of its design unit, and of the last token before
//! it was made. Every node takes the place where the parser is, and copies keep it. A node that
//! the lowering makes has none, unless it is given one.
class SourcePlace final {
    static SourcePlace s_now;  // Where the parser is
    static uint32_t s_units;  // Units so far
    uint32_t m_unit;  // Zero for no place
    uint32_t m_at;  // Tokens before it in the unit

    constexpr SourcePlace(uint32_t unit, uint32_t at)
        : m_unit{unit}
        , m_at{at} {}

public:
    SourcePlace()
        : SourcePlace{s_now} {}
    SourcePlace(const SourcePlace&) = default;
    SourcePlace& operator=(const SourcePlace&) = default;
    static void nextToken() { ++s_now.m_at; }
    static void nextUnit() { s_now = SourcePlace{++s_units, 0}; }
    static void endFile() { s_now = SourcePlace{0, 0}; }

    bool known() const { return m_unit != 0; }
    bool sameUnit(const SourcePlace& other) const { return m_unit == other.m_unit; }
    // Other units are complete before they are used
    bool isAfter(const SourcePlace& other) const { return !sameUnit(other) || m_at > other.m_at; }
    bool isBefore(const SourcePlace& other) const { return sameUnit(other) && m_at < other.m_at; }
};

//! The places of a declaration. It hides an outer one of the same name from its beginning on, but
//! is visible only from its end on (IEEE 1076-2008 12.3).
struct DeclPlace final {
    SourcePlace begin;
    SourcePlace end;
    void close() { end = SourcePlace{}; }
};

//! Port mode as written in a port clause
enum class PortMode : uint8_t { INPUT, OUTPUT, INOUT };

struct Expr;
struct TypeSpec;
struct Declaration;  // V3VhdlNativeBind.h, as the next two
struct TypeDef;
class Declarations;
class Metavalues;
class Region;
struct PackageInstance;
using ExprP = std::unique_ptr<Expr>;

struct Expr final {
    enum Kind : uint8_t {
        INT_LIT,  // intValue
        REAL_LIT,  // realValue
        PHYS_LIT,  // text/spelling: unit name, realValue: the abstract literal unscaled
        BITS_LIT,  // bits
        STRING_LIT,  // spelling: a string value that is not a bit-vector literal
        CHAR_LIT,  // charValue
        NAME,  // text/spelling
        TRUE_LIT,
        FALSE_LIT,
        PAREN,  // a
        UNARY,  // text=operator, a
        BINARY,  // text=operator, a, b
        INDEX,  // a=prefix, args. As parsed, also a call without named actuals or a conversion
        CALL,  // Subprogram call: args=actuals, see formalNames and formalPlaces.
               // As parsed, text=folded name, a=the whole name if it is an expanded one. Once
               // bound, every call but that of a predefined operator, text=name of its declaration
        CONVERSION,  // a=operand, text=type mark. Made by the binder
        SLICE,  // a=prefix, b=left, c=right, text="downto"/"to"
        ATTR,  // a=prefix, text=attribute name, args=optional attribute parameter
        QUAL,  // a=operand, text=type mark of a type qualification
        SELECTED,  // a=prefix, text=selected name (record element or package member)
        AGG_OTHERS,  // a=value
        AGG_POSITIONAL,  // args=element values, leftmost index first
        AGG_NAMED,  // args=values, choices=one choice list per value
        UNAFFECTED,  // `unaffected`: a waveform that leaves the assignment target unchanged
        // External name `<< class path : subtype >>`: text=class, a=path as a chain of
        // SELECTED names, intValue=`^` levels up (-1 when the path is absolute),
        // typeSpec=subtype
        EXTERNAL,
    } kind;
    FileLine* flp = nullptr;  // Source location
    std::string text;  // Name/operator, folded
    std::string spelling;  // Name as written
    int64_t intValue = 0;  // INT_LIT value
    double realValue = 0;  // REAL_LIT value; PHYS_LIT: the abstract literal, unscaled
    char charValue = 0;  // CHAR_LIT value
    std::string bits;  // BITS_LIT: one character per bit, msb first
    ExprP a, b, c;  // Operands and prefixes; roles depend on kind
    std::vector<ExprP> args;  // Arguments and elements; roles depend on kind
    // AGG_NAMED: the choices associated with each element value; an empty list marks a
    // positional association
    std::vector<std::vector<ExprP>> choices;
    // CALL, as parsed: the formal associated with each actual, empty for a positional actual
    std::vector<std::string> formalNames;
    // CALL, once bound: the actuals are in the order of the formals. The place of the formal of
    // each, or empty if these are the first ones.
    std::vector<std::size_t> formalPlaces;
    std::shared_ptr<const TypeSpec> typeSpec;  // EXTERNAL: the subtype; shared by copies
    // UNARY/BINARY: the predefined operator, not a user's. STRING_LIT: of type string
    bool predefined = false;
    bool implied = false;  // UNARY/BINARY: made for a choice, which has the predefined operator
    // The names before the type mark of a QUAL or a CONVERSION, before an operator called as a
    // function, and those of the whole mark in a SLICE `v(mark range 3 downto 0)`
    std::vector<std::string> prefix;
    SourcePlace place;
    // What the binder found
    enum Role : uint8_t {
        ROLE_NONE,
        ROLE_UNKNOWN,  // It has an operand whose type depends on something unsupported
        ROLE_VALUE,  // An object, a literal, a predefined operation or attribute
        ROLE_TYPE,  // A type, or a range
        ROLE_FIELD,  // A record element, or the object of an access value
        ROLE_CALL,
        ROLE_CONVERSION,
        ROLE_QUALIFIED,
        ROLE_INDEX,
        ROLE_SLICE,
        ROLE_CALL_INDEX,  // An element or a slice of the result of a call without actuals
        ROLE_CALL_SLICE,
        ROLE_PART  // Several elements of the array aggregate around it
    } role = ROLE_NONE;
    const Declaration* declp = nullptr;  // The object, literal, subprogram or type
    const TypeDef* basep = nullptr;  // The base type of the value
    //! Names this expression in tables. Its address does not, as an expression that is made
    //! later can have the same one.
    uint64_t serial = nextSerial();
    uint64_t source = serial;  // Of the expression that this is a copy of, or its own
    bool shared = false;  // The statement evaluates the source once, for all copies

    static uint64_t nextSerial() {
        static uint64_t s_serial = 0;
        return ++s_serial;
    }

    explicit Expr(Kind kind_)
        : kind{kind_} {}
    //! CALL, once bound: the place of the formal of an actual
    std::size_t formalOf(std::size_t actual) const {
        return formalPlaces.empty() ? actual : formalPlaces[actual];
    }
};

struct Stmt;
using StmtP = std::unique_ptr<Stmt>;

//! Whether an expression or a part of it, but not a choice of an aggregate, is of some kind
template <typename T_Func>
bool anyPart(const Expr& expr, const T_Func& func) {
    const auto any = [&](const ExprP& partp) { return partp && anyPart(*partp, func); };
    return func(expr) || any(expr.a) || any(expr.b) || any(expr.c)
           || std::any_of(expr.args.begin(), expr.args.end(), any);
}

//! Whether an attribute names one index range of an array, which a bracketed index selects:
//! A'LEFT(N), A'RIGHT(N), A'HIGH(N), A'LOW(N), A'RANGE(N), A'REVERSE_RANGE(N), A'LENGTH(N)
//! and A'ASCENDING(N) of IEEE 1076-2008 16.2.3. The attributes that take a *value*, like
//! `T'pos(red)`, are not among them.
bool isIndexRangeAttribute(const std::string& attribute);

//! Like anyPart, for the parts whose value the value of the expression depends on. The bounds
//! of an object do not depend on its value, only on the bounds of the slices of it.
template <typename T_Func>
bool anyValue(const Expr& expr, const T_Func& func) {
    const auto any = [&](const ExprP& partp) { return partp && anyValue(*partp, func); };
    if (expr.kind == Expr::ATTR && isIndexRangeAttribute(expr.text)) {
        const Expr* prefixp = expr.a.get();
        while (prefixp->kind == Expr::INDEX || prefixp->kind == Expr::SELECTED
               || prefixp->kind == Expr::SLICE) {
            if (any(prefixp->b) || any(prefixp->c)) return true;
            prefixp = prefixp->a.get();
        }
        return prefixp->kind != Expr::NAME && anyValue(*prefixp, func);
    }
    return func(expr) || any(expr.a) || any(expr.b) || any(expr.c)
           || std::any_of(expr.args.begin(), expr.args.end(), any);
}

//! The elements of a literal as written, in upper case, or nothing for any other expression
inline std::string logicSpelling(const Expr& expr) {
    std::string text;
    if (expr.kind == Expr::CHAR_LIT) text = std::string(1, expr.charValue);
    if (expr.kind == Expr::BITS_LIT || expr.kind == Expr::STRING_LIT) text = expr.spelling;
    for (char& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

//! Deep copy of an expression
inline ExprP cloneExpr(const Expr& expr) {
    ExprP out = std::make_unique<Expr>(expr.kind);
    out->flp = expr.flp;
    out->text = expr.text;
    out->spelling = expr.spelling;
    out->intValue = expr.intValue;
    out->realValue = expr.realValue;
    out->charValue = expr.charValue;
    out->bits = expr.bits;
    out->formalNames = expr.formalNames;
    out->formalPlaces = expr.formalPlaces;
    out->typeSpec = expr.typeSpec;
    out->predefined = expr.predefined;
    out->source = expr.source;
    out->shared = expr.shared;
    out->implied = expr.implied;
    out->prefix = expr.prefix;
    out->place = expr.place;
    out->role = expr.role;
    out->declp = expr.declp;
    out->basep = expr.basep;
    out->a = expr.a ? cloneExpr(*expr.a) : ExprP{};
    out->b = expr.b ? cloneExpr(*expr.b) : ExprP{};
    out->c = expr.c ? cloneExpr(*expr.c) : ExprP{};
    for (const ExprP& argp : expr.args) out->args.push_back(argp ? cloneExpr(*argp) : ExprP{});
    for (const std::vector<ExprP>& choiceList : expr.choices) {
        std::vector<ExprP> copy;
        for (const ExprP& choicep : choiceList) {
            copy.push_back(choicep ? cloneExpr(*choicep) : ExprP{});
        }
        out->choices.push_back(std::move(copy));
    }
    return out;
}

//! The delays of a waveform and its values after the first one, which the statement holds
struct Waveform final {
    ExprP after;  // Delay of the first value, null when it has none
    std::vector<std::pair<ExprP, ExprP>> more;  // (value, delay), in source order
};

//! How a signal assignment delays its values (IEEE 1076-2008 10.5.2.1)
struct DelayClause final {
    ExprP reject;  // Pulse rejection limit of `reject ... inertial`
    bool transport = false;  // `transport` instead of the inertial delay
    std::vector<Waveform> waveforms;  // One for each value of the assignment, in order
};

//! Copy the delays of an assignment, of all its values or of one
inline DelayClause cloneDelays(const DelayClause& delays, std::size_t first = 0,
                               std::size_t count = SIZE_MAX) {
    DelayClause out;
    out.transport = delays.transport;
    if (delays.reject) out.reject = cloneExpr(*delays.reject);
    for (std::size_t i = first; i < delays.waveforms.size() && i - first < count; ++i) {
        const Waveform& waveform = delays.waveforms[i];
        out.waveforms.emplace_back();
        if (waveform.after) out.waveforms.back().after = cloneExpr(*waveform.after);
        for (const auto& element : waveform.more) {
            out.waveforms.back().more.emplace_back(
                cloneExpr(*element.first), element.second ? cloneExpr(*element.second) : ExprP{});
        }
    }
    return out;
}

struct Stmt final {
    enum Kind : uint8_t {
        ASSIGN,
        VAR_ASSIGN,
        IF,
        CASE,
        FOR,
        WHILE,
        LOOP,
        EXIT,
        NEXT,
        WAIT,
        REPORT,
        ASSERT,  // `assert`; the condition is value, the message is message
        RETURN,  // Subprogram return; value is the function result, null for a procedure
        CALL,  // Procedure call statement; value is the call
    } kind;
    FileLine* flp = nullptr;  // Source location
    ExprP target;  // ASSIGN/VAR_ASSIGN
    //! ASSIGN: `force` writes value over the drivers, `release` (value is `unaffected`) ends it
    enum Force : uint8_t { FORCE_NONE, FORCE_SET, FORCE_RELEASE } force = FORCE_NONE;
    ExprP value;  // ASSIGN/VAR_ASSIGN/RETURN; CALL: the call expression
    DelayClause delays;  // ASSIGN
    // IF: (condition, body); a null condition marks the final else
    std::vector<std::pair<ExprP, std::vector<StmtP>>> branches;
    ExprP selector;  // CASE: the case expression; IF: that of a matching case, or null
    // CASE: (choices, body); an empty choice list marks "others"
    std::vector<std::pair<std::vector<ExprP>, std::vector<StmtP>>> caseItems;
    // WAIT: value holds the `until` condition; an empty one suspends forever
    std::vector<ExprP> waitItems;  // WAIT: the signals of `on`
    bool waitForever = false;  // WAIT without `until`, `on` or `for`
    ExprP delay;  // WAIT: `for <delay>`, a timeout beside `until` or `on`
    ExprP message;  // ASSERT: the `report` text, null for the default
    ExprP severityExpr;  // REPORT/ASSERT: a severity that is not a level written by name
    //! Severity of a report or an assert, which decides whether the run continues
    enum Severity : uint8_t { SEV_NOTE, SEV_WARNING, SEV_ERROR, SEV_FAILURE } severity = SEV_NOTE;
    // FOR: loop variable over b..c, ascending when rangeAscending
    std::string loopVar;
    const Declaration* loopDeclp = nullptr;  // What the binder declared for it
    bool rangeAscending = true;  // FOR: true for an ascending range
    std::string loopLabel;  // Label of the loop, empty when unlabeled
    ExprP b, c;  // FOR: range bounds b..c, in written order
    std::vector<StmtP> body;  // Loop body statements

    bool alternatives = false;  // IF, CASE: one assignment to a target, with several values

    //! What the source calls a CASE
    const char* caseName() const {
        return alternatives ? "selected assignment" : "case statement";
    }

    explicit Stmt(Kind kind_)
        : kind{kind_} {}
    std::string label;  // Folded, empty when unlabeled
    ExprP severityName;  // REPORT/ASSERT: the level that is written by name
    DeclPlace place;  // FOR: that of the parameter
};

//! A name that a declaration declares, folded and as written. The full declaration of a deferred
//! constant has the Declaration of the deferred one.
struct DeclaredName final : std::pair<std::string, std::string> {
    using std::pair<std::string, std::string>::pair;
    const Declaration* declp = nullptr;  // What the binder declared for it
};
using DeclaredNames = std::vector<DeclaredName>;

struct TypeSpec final {
    std::string mark;  // Folded type mark
    std::string resolution;  // Folded name of a resolution function written before the mark
    bool resolvesElements = false;  // It is in parentheses, so it is for the elements
    const Declaration* resolutionDeclp = nullptr;  // The same, bound
    // The names before those of the mark and of the function
    std::vector<std::string> prefix, resolutionPrefix;
    std::vector<std::string> rangeMark;  // The mark in `mark range left to right`
    SourcePlace place;
    const Declaration* declp = nullptr;  // What the binder found for the mark: a type or a view
    const TypeDef* basep = nullptr;  // Its base type, or that of the object
    std::string objectName;  // A `name'subtype` indication: the mark above is an object
    bool elementMark = false;  // The indication is `name'element`: an array's element type
    // The whole prefix of a `'subtype`/`'element` when it is more than the object's name
    std::shared_ptr<const Expr> objectPrefix;
    FileLine* flp = nullptr;  // Source location
    bool hasRange = false;  // A range constraint is present, bounded by left and right
    bool ascending = false;  // "to", else "downto"
    // Range bounds, in written order; see hasRange. Without `right`, `left` stands for the whole
    // range: it is a range attribute, or in an index constraint the name of a discrete subtype.
    ExprP left, right;
    // A record subtype constraint names a discrete range per member: rec_t(x(3 downto 0), ...)
    struct MemberConstraint final {
        FileLine* flp = nullptr;
        std::string name;  // Folded member name
        bool ascending = false;  // "to", else "downto"
        ExprP lo, hi;  // Bounds in written order, e.g. 3 downto 0 -> lo=3, hi=0
        ExprP range;  // Instead of these a range attribute or a subtype: rec_t(x(sig'range))
        std::vector<std::string> rangeMark;  // As in TypeSpec
        // Constraints of the member's elements, outermost first: rec_t(x(0 to 3)(y(7 downto 0)))
        std::vector<TypeSpec> elementConstraints;
        bool open = false;  // `(open)`: the member's own range is left to its use
        // Constraints of the members of a record-typed member: rec_t(r(f(7 downto 0)))
        std::vector<MemberConstraint> nested;
    };
    // Per-member discrete ranges of a record subtype constraint
    std::vector<MemberConstraint> memberConstraints;
    // A nested-array subtype indication `t(r1)(r2, ...)` beyond the first index range
    // (which lives in this spec's own hasRange/left/right), outermost first, innermost last
    std::vector<TypeSpec> indexConstraints;
    //! Whether a type is written, by its mark or as the subtype of an object
    bool isGiven() const { return !mark.empty() || !objectName.empty(); }
};

struct PortDecl final {
    FileLine* flp = nullptr;  // Source location
    DeclaredNames names;  // (folded, spelling)
    PortMode dir = PortMode::INPUT;  // Port mode
    TypeSpec type;  // Subtype indication; of a view port, the `of` record type if written
    ExprP init;  // Default value for an unassociated input
    bool isView = false;  // VHDL-2019 interface view port: `view V` replaces the mode
    TypeSpec viewMark;  // The view's name, see isView
    bool viewConverse = false;  // The view is written `V'converse`
    bool viewArray = false;  // `view (V) of array_type`: an array of views
    DeclPlace place;
};

//! What a declaration declares
enum class NameClass : uint8_t {
    NONE,
    COMPONENT,
    CONSTANT,
    FILE,
    FUNCTION,
    LABEL,
    LIBRARY,
    LITERAL,  // Enumeration literal
    PACKAGE,
    PROCEDURE,
    SIGNAL,
    TYPE,
    UNIT,  // Physical unit
    VARIABLE,
    VIEW
};

//! The part `of names : class` of an attribute specification
struct AttributeSpec final {
    struct Name final {
        std::string name;  // Folded
        std::string spelling;  // As written
        FileLine* flp;  // Source location
        bool hasSignature;  // `f[integer return bit]`, which `x'attribute` does not tell apart
    };
    std::vector<Name> names;
    bool all = false;  // `all`: every name of the class that the region declares so far
    bool others = false;  // `others`: those of them that do not have the attribute yet
    std::string entityClass;  // Folded
};

struct Decl final {
    enum Kind : uint8_t { SIGNAL, CONSTANT, VARIABLE, FILE } kind;
    FileLine* flp = nullptr;  // Source location
    // Declared names as (folded, spelling)
    DeclaredNames names;
    TypeSpec type;  // Subtype indication of the declared objects
    ExprP init;  // Initial value, if any
    ExprP fileMode;  // FILE: the open mode, null for reading
    // CONSTANT: the attribute specification that it is. The binder makes the names, `x'attribute`
    std::unique_ptr<AttributeSpec> attributep;
    DeclPlace place;
    explicit Decl(Kind kind_)
        : kind{kind_} {}
};

struct SubprogramDecl;

//! One entity generic: a constant with an optional default value
struct GenericDecl final {
    FileLine* flp = nullptr;  // Source location
    bool sameAsLast = false;  // In one declaration with the generic before it, as in `a, b : t`
    bool isType = false;  // A generic type parameter; type and init are unused
    bool isSubprogram = false;  // A generic subprogram parameter; only names is modelled
    // Declared names as (folded, spelling)
    DeclaredNames names;
    TypeSpec type;  // Subtype indication
    ExprP init;  // Default value, if any
    // Text of the value that -G gives it. The binder makes it the default, as its type is known
    // there; `givenFlp` is null if there is none.
    std::string given;
    FileLine* givenFlp = nullptr;
    std::shared_ptr<const SubprogramDecl> spec;  // The specification of a generic subprogram
    std::vector<std::string> defaultName;  // Its default: the name, or `<>`
    // The generic subprograms it declares: itself, or the `=` and `/=` of a generic type
    std::vector<const Declaration*> subprogramps;
    DeclPlace place;
};

//! `alias name [: subtype_mark] is designator [ signature ];` renames an existing
//! object, slice or subprogram
struct AliasDecl final {
    FileLine* flp = nullptr;  // Source location
    std::string name;  // Folded
    std::string spelling;  // As written
    bool hasSignature = false;  // `[ ... ]`: the designator denotes a subprogram
    std::vector<TypeSpec> signature;  // The parameter types the signature lists
    TypeSpec signatureReturn;  // Its result type, without a mark for a procedure
    TypeSpec mark;  // Optional subtype indication, which fixes the alias's index bounds
    ExprP designator;  // The aliased object, slice or subprogram
    const Declaration* declp = nullptr;  // What the binder declared for it
    DeclPlace place;
};

//! A type, subtype or alias declaration
struct TypeDecl final {
    enum Kind : uint8_t { ENUM, ARRAY, RECORD, SUBTYPE, PHYSICAL, VIEW } kind;
    FileLine* flp = nullptr;  // Source location
    std::string name;  // Folded
    std::string spelling;  // As written
    const Declaration* declp = nullptr;  // What the binder declared for it
    DeclaredNames literals;  // ENUM: (folded, spelling)
    TypeSpec base;  // SUBTYPE: base mark and optional constraint; ARRAY: element type
    bool isNumeric = false;  // SUBTYPE: a new integer or floating-point type, with a range
    TypeSpec index;  // ARRAY: index constraint
    // ARRAY: further index constraints of a multi-dimensional type `array (i1, i2, ...)`,
    // outermost first; `index` holds the first
    std::vector<TypeSpec> indexes;
    struct Member final {
        // Field names as (folded, spelling)
        DeclaredNames names;
        TypeSpec type;  // Field subtype indication; VIEW: the view a nested element names
        PortMode mode = PortMode::INPUT;  // VIEW: mode of the element, unless it names a view
        bool isView = false;  // VIEW: the element is itself a view named by type
        bool isArray = false;  // VIEW: `view (v)`, an array of views
        bool converse = false;  // VIEW: the nested view is written `v'converse`
    };
    std::vector<Member> members;  // RECORD; VIEW: the elements, with base the record type

    // PHYSICAL: one `unit_name [= <numeric> <unit_name>]` line; the value names an earlier
    // unit of the same type, or a predefined unit of `time'
    struct Unit final {
        FileLine* flp = nullptr;  // Source location
        std::string name;  // Folded
        std::string spelling;  // As written
        ExprP value;  // Scale: a physical literal in an earlier unit; null for the base unit
    };
    std::vector<Unit> units;  // PHYSICAL, in declaration order; the first sets the step unit
    DeclPlace place;

    explicit TypeDecl(Kind kind_)
        : kind{kind_} {}
};

//! One formal parameter of a subprogram
struct FormalDecl final {
    enum Class : uint8_t { CONSTANT, VARIABLE, SIGNAL } cls = CONSTANT;
    FileLine* flp = nullptr;  // Source location
    // Declared names as (folded, spelling)
    DeclaredNames names;
    PortMode mode = PortMode::INPUT;  // Parameter mode
    TypeSpec type;  // No range and no constraint mark: unconstrained
    ExprP init;  // Default actual
    bool isFile = false;  // Of class `file`, which `cls` does not tell
};

//! One use clause: `use [lib.]pkg.all` or `use [lib.]pkg.decl`, which makes one
//! declaration visible rather than the whole package (IEEE 1076-2008 12.4)
struct UseClause final {
    std::string lib;  // Not modelled beyond the record
    std::string pkg;  // Folded package name
    std::string decl;  // The one declaration named; empty for `.all`
    FileLine* flp = nullptr;  // Source location
    SourcePlace place;
};

//! One name of a library clause
struct LibraryName final {
    std::string name;  // Folded
    FileLine* flp = nullptr;  // Source location
    SourcePlace place;
};

//! `context lib.name;`
struct ContextReference final {
    std::vector<std::string> names;  // Folded, the library first
    FileLine* flp = nullptr;  // Source location
    SourcePlace place;
};

//! The context clause of one design unit, as it is written before that unit. An architecture or
//! a package body also sees that of its primary unit, which is not repeated here.
struct ContextClause VL_NOT_FINAL {
    std::vector<LibraryName> libraries;
    // Use clauses. A unit has those of its own declarative part here too.
    std::vector<UseClause> uses;
    std::vector<ContextReference> contexts;
    // The instances of packages in the declarative part of an entity or an architecture
    std::vector<const PackageInstance*> packages;
    std::set<std::string> neededPackages;  // The analyzed packages that it names, from the binder
};

//! What has a context clause of its own. These are only moved: with Visual C++ the move
//! constructor of a std::set may throw, and a growing std::vector then copies its elements,
//! unless they have no copy constructor.
struct DesignUnit VL_NOT_FINAL : ContextClause {
    std::set<std::string> mentions;  // Every identifier in its text, folded
    std::set<std::string> componentNames;  // Every one declared in it, as written
    std::vector<FileLine*> skippedPsl;  // Each statement of PSL in it
    DesignUnit() = default;
    DesignUnit(DesignUnit&&) = default;
    DesignUnit& operator=(DesignUnit&&) = default;
};

//! A function or procedure declaration; `hasBody` is false for a package prototype, whose
//! body arrives with the package body
struct SubprogramDecl final {
    enum Kind : uint8_t { FUNCTION, PROCEDURE } kind;
    bool impure = false;  // `impure` prefix; no subprogram may read a signal yet
    bool hasBody = false;  // False for a package prototype with no body yet
    FileLine* flp = nullptr;  // Source location
    std::string unitName;  // The package that declares it, if any: a body sees that package
    std::string name;  // Folded
    std::string spelling;  // As written
    std::vector<FormalDecl> formals;  // Formal parameters
    TypeSpec returnType;  // FUNCTION
    std::vector<TypeDecl> types;  // Declarative part of the body
    std::vector<Decl> decls;  // Object declarations of the body
    std::vector<AliasDecl> aliases;  // Alias declarations of the body
    std::vector<SubprogramDecl> subprograms;  // Nested declarations, visible in the body
    std::vector<UseClause> uses;  // Use clauses of the body
    std::vector<StmtP> body;  // Statements of the body
    bool reports = false;  // Its text has a `report` or an `assert`
    bool readsExternal = false;  // Its text has an external name
    // The declarations outside of it that it names, and those that the defaults of its formals do
    std::set<const Declaration*> named;
    std::set<const Declaration*> defaultNamed;
    //! What a call does, each of these more than the one before
    enum Behaviour : uint8_t {
        SILENT,  // It only gives a value, the same one for the same actuals
        REPORTS,  // It may also print something or stop the simulation
        VARIES  // It may give another value later, or have an effect
    };
    std::vector<Decl> files;  // As in LocalDecls
    DeclPlace place;  // That of its specification
    const Declaration* declp = nullptr;  // What the binder made of it, one for a body too

    explicit SubprogramDecl(Kind kind_)
        : kind{kind_} {}
};

struct Concurrent;

struct Process final {
    FileLine* flp = nullptr;  // Source location
    bool hasSensitivity = false;  // Sensitivity list is present, including process(all)
    bool sensitivityAll = false;  // process(all): every signal the body reads
    bool concurrent = false;  // Its body is a concurrent statement, whose signals resume it
    std::vector<std::string> sensitivity;  // Folded names
    std::vector<ExprP> sensitivityNames;  // The same as written
    // Element designators (`rec.field`, `v(i)`, `v(hi downto lo)`): each denotes a
    // subelement signal of the process's sensitivity list (IEEE 1076-2008 10.2)
    std::vector<ExprP> sensitivityElems;
    std::vector<Decl> decls;  // Variables of the process declarative part
    std::vector<TypeDecl> types;  // Types declared by the process
    std::vector<UseClause> uses;  // Use clauses of the process declarative part
    std::vector<SubprogramDecl> subprograms;  // Procedures and functions of the process
    std::vector<AliasDecl> aliases;  // Aliases of the process declarative part
    std::vector<StmtP> body;  // Sequential statements of the process
};

struct Declaration;

//! What a generic subprogram stands for in one instance. A generic type has two of them, its
//! `=` and `/=` (IEEE 1076-2019 6.5.3).
struct SubprogramActual final {
    const Declaration* formalp;
    const Declaration* actualp;
};

//! One `formal => actual` of a port map; an `open` actual has no expression
struct PortAssoc final {
    FileLine* flp = nullptr;  // Source location
    std::string formal;  // Folded
    std::string formalSpelling;  // As written
    // A formal that names part of a port, `p(1).f(3 downto 0) => ...`: its name, from `p` on
    ExprP formalPart;
    ExprP actual;  // Null for `open`
    std::string verilog;  // A generic that Verilog sets: its value, see V3VhdlGenerics
    ExprP partDefault;  // For an `open` part: the whole port's default in the component
    // `f(port) => actual`: the conversion from the formal to the actual, if any. The binder takes
    // it from formalPart, which keeps the part of the port that is its operand.
    ExprP conversion;
};

//! A component declaration: the interface a component instantiation binds to
struct ComponentDecl final {
    FileLine* flp = nullptr;  // Source location
    std::string name;  // Folded
    std::string spelling;  // As written
    std::vector<GenericDecl> generics;  // Generic interface
    std::vector<PortDecl> ports;  // Port interface
    DeclPlace place;
};

//! The declarative part of a block or a generate body
struct LocalDecls VL_NOT_FINAL {
    std::vector<Decl> decls;  // Object declarations
    std::vector<TypeDecl> types;  // Type declarations
    std::vector<AliasDecl> aliases;  // Alias declarations
    std::vector<SubprogramDecl> subprograms;  // Subprogram declarations
    std::vector<ComponentDecl> components;  // Component declarations
    std::vector<UseClause> uses;  // Use clauses
    std::vector<Decl> files;  // File declarations that are not lowered, without their name
};

//! One branch of a conditional generate. A null condition marks the final else
//! part, which is taken only when no preceding condition is true.
struct GenBranch final : LocalDecls {
    ExprP cond;  // Condition of this branch; null for the final else
    std::vector<ExprP> choices;  // Those of a case generate; empty for `others`
    std::string label;  // `if label: cond generate`, folded, or empty
    std::vector<std::unique_ptr<Concurrent>> stmts;  // Concurrent statements of the branch
};

struct Concurrent final : LocalDecls {  // BLOCK/GEN_FOR: its declarative part
    enum Kind : uint8_t {
        ASSIGN,
        COND_ASSIGN,
        PROCESS,
        GEN_FOR,
        GEN_IF,
        BLOCK,
        INSTANCE,
        ASSERT,  // `assert`; the condition is target, the message is value
        CALL,  // Concurrent procedure call; value is the call
    } kind;
    //! Severity of a concurrent assertion, which decides whether the run continues
    Stmt::Severity severity = Stmt::SEV_NOTE;
    ExprP severityExpr;  // ASSERT: see Stmt
    ExprP severityName;  // ASSERT: see Stmt
    std::string label;  // Folded, empty when unlabeled
    std::string labelSpelling;  // As written
    DeclPlace place;  // GEN_FOR: that of the parameter
    FileLine* flp = nullptr;  // Source location
    ExprP target;  // ASSIGN/COND_ASSIGN
    ExprP value;  // ASSIGN
    // COND_ASSIGN: (value, condition); a null condition marks the final else
    std::vector<std::pair<ExprP, ExprP>> alternatives;
    ExprP selector;  // GEN_IF for a case generate
    std::unique_ptr<Process> process;  // PROCESS
    // GEN_FOR: loop variable over lo..hi; BLOCK: plain statement list
    std::string loopVar;
    const Declaration* loopDeclp = nullptr;  // What the binder declared for it
    bool rangeAscending = true;  // GEN_FOR: true for an ascending range
    ExprP lo, hi;  // GEN_FOR: range bounds lo..hi
    // INSTANCE: the instantiated entity and its port associations
    std::string instanceLabel;
    std::string instanceName;  // Folded entity or component name
    const ComponentDecl* componentp = nullptr;  // The component, once bound, if it names one
    std::vector<std::string> instancePrefix;  // The names before it
    // INSTANCE: the selected architecture, empty when none or `-` names any
    std::string architectureName;
    // True for a direct `entity work.X`; false when the instantiation names a component
    bool entityInstantiation = false;
    bool entityChosen = false;  // A configuration names the entity or module of the component
    // True for `label : configuration work.X`: instanceName holds X until the configuration
    // names the entity and its architecture
    bool configurationInstantiation = false;
    DelayClause delays;  // ASSIGN/COND_ASSIGN
    bool association = false;  // ASSIGN: connects a port to its actual, which takes no delta
    std::vector<PortAssoc> associations;  // INSTANCE and BLOCK: port map associations
    // INSTANCE and BLOCK: the `generic map` associations, formal names the generic constant
    std::vector<PortAssoc> genericAssociations;
    std::vector<SubprogramActual> subprogramActuals;  // What the binder found for them
    std::vector<GenericDecl> generics;  // BLOCK: the header's generic clause
    std::vector<PortDecl> ports;  // BLOCK: the header's port clause
    std::vector<std::unique_ptr<Concurrent>> body;  // GEN_FOR/BLOCK: statements
    std::vector<GenBranch> branches;  // GEN_IF: in source order
    explicit Concurrent(Kind kind_)
        : kind{kind_} {}
    Concurrent(const Concurrent&) = delete;
    Concurrent& operator=(const Concurrent&) = delete;
};

struct EntityUnit final : DesignUnit {
    std::string name;  // Folded
    std::string spelling;  // As written
    std::string libname;  // Library name the file was requested in
    bool inLibrary = false;  // File came from a -v/--library file
    FileLine* flp = nullptr;  // Source location
    std::vector<PortDecl> ports;  // Port clause
    // Entity declarative items, visible in every architecture of the entity
    std::vector<Decl> decls;
    std::vector<TypeDecl> types;  // Type declarations of the entity
    std::vector<AliasDecl> aliases;  // Alias declarations of the entity
    // Generic constants, visible in the port clause and every architecture
    std::vector<GenericDecl> generics;
    std::vector<SubprogramDecl> subprograms;  // Subprogram declarations of the entity
    std::vector<ComponentDecl> components;  // Component declarations of the entity
    // The entity statement part: concurrent assertions and passive processes
    std::vector<std::unique_ptr<Concurrent>> stmts;
    std::vector<Decl> files;  // As in LocalDecls
    DeclPlace place;
};

struct Architecture final : DesignUnit {
    std::string name;  // Folded
    std::string entityName;  // Folded
    std::string libname;  // Library name the file was requested in
    bool inLibrary = false;  // File came from a -v/--library file
    FileLine* flp = nullptr;  // Source location
    std::vector<Decl> decls;  // Object declarations of the architecture
    std::vector<TypeDecl> types;  // Type declarations of the architecture
    std::vector<AliasDecl> aliases;  // Alias declarations of the architecture
    std::vector<SubprogramDecl> subprograms;  // Subprogram declarations of the architecture
    std::vector<ComponentDecl> components;  // Component declarations of the architecture
    std::vector<std::unique_ptr<Concurrent>> stmts;  // Concurrent statements of the architecture
    std::vector<Decl> files;  // As in LocalDecls
    const Region* regionp = nullptr;  // Of its declarations, from the binder
    DeclPlace place;
};

//! A package declaration or body; its declarative part is elaborated once
struct PackageUnit final : DesignUnit {
    std::string name;  // Folded
    std::string spelling;  // As written
    std::string libname;  // Library name the file was requested in
    std::vector<GenericDecl> generics;  // Generic parameters: the package is a template
    bool inLibrary = false;  // File came from a -v/--library file
    bool isBody = false;  // Package body: completes the constants declared by the spec
    FileLine* flp = nullptr;  // Source location
    std::vector<Decl> decls;  // Object declarations of the package
    std::vector<TypeDecl> types;  // Type declarations of the package
    std::vector<AliasDecl> aliases;  // Alias declarations of the package
    std::vector<SubprogramDecl> subprograms;  // Prototypes in a spec, bodies in a body
    std::vector<ComponentDecl> components;  // Component declarations of the package
    std::vector<Decl> files;  // As in LocalDecls
    DeclPlace place;
    const Region* regionp = nullptr;  // The one of the specification, from the binder
};
//! `package NAME is new BASE [generic map (...)];` instantiates a generic package
struct PackageInstance final : DesignUnit {
    std::string name;  // Folded
    std::string spelling;  // As written
    std::string libname;  // Library name the file was requested in
    bool inLibrary = false;  // File came from a -v/--library file
    FileLine* flp = nullptr;  // Source location
    std::string baseName;  // Folded generic package being instantiated
    std::vector<std::string> basePrefix;  // The names before it
    DeclPlace place;  // In the unit that declares it, or in one of its own
    std::vector<PortAssoc> genericAssociations;  // Generic map associations
    std::vector<SubprogramActual> subprogramActuals;  // What the binder found for them
    const Region* regionp = nullptr;  // Of its declarations, from the binder
    const Region* templatep = nullptr;  // The one of the generic package
    bool inner = true;  // In an entity or an architecture, see ContextClause
};

//! One component binding of a configuration: `for <instances> : <comp> use entity <lib>.<ent>;`
struct ConfigBinding final {
    std::string instances;  // Folded instance labels, comma separated as written
    bool all = false;  // `all` instead of a label list
    bool others = false;  // `others` instead of a label list
    std::string component;  // Folded component name
    std::string architecture;  // Folded architecture the `use entity` clause selects, or empty
    std::string libname;  // Library named by the `use entity` clause
    std::string entity;  // Folded entity name the `use entity` clause binds
    std::string configuration;  // Folded name after `use configuration`, or empty
    std::vector<PortAssoc> genericMap;  // `generic map (...)` of the binding indication
    std::vector<SubprogramActual> subprogramActuals;  // What the binder found for them
    FileLine* flp = nullptr;  // Source location
};

//! A configuration design unit: binds the component specifications of one architecture
struct ConfigurationUnit final : DesignUnit {
    std::string name;  // Folded
    std::string spelling;  // As written
    std::string libname;  // Library name the file was requested in
    bool inLibrary = false;  // File came from a -v/--library file
    FileLine* flp = nullptr;  // Source location
    std::string entityName;  // Folded entity the configuration configures
    std::string archName;  // Folded architecture of that entity
    std::vector<ConfigBinding> bindings;  // Component bindings
    std::vector<std::string> usedConfigurations;  // Folded names of `use configuration`
};

//! A context declaration: a named bundle of library and use clauses
struct ContextUnit final : DesignUnit {
    std::string name;  // Folded
    FileLine* flp = nullptr;  // Source location
};

//! A design unit with an unsupported construct, which is not parsed from there on
struct UnparsedUnit final {
    FileLine* flp;  // Source location of the construct
    std::string what;  // What it is
    std::set<std::string> names;  // Of the unit, and of the entity that it belongs to
    bool isEntity;  // It is an entity, which has only one name
    std::string libname;  // Its library
};

//! Design units parsed from all source files, in source order
struct DesignLibrary final {
    std::vector<UnparsedUnit> unparsed;
    std::vector<EntityUnit> entities;  // Entity units
    std::vector<Architecture> archs;  // Architecture units
    std::vector<PackageUnit> packages;  // Specs and bodies, in source order
    std::vector<PackageInstance> packageInstances;  // Generic-package instances
    std::vector<ConfigurationUnit> configurations;  // Configuration units
    std::vector<ContextUnit> contexts;  // Context declarations, in source order
    std::set<std::string> externalConstants;  // Names of `<< constant >>` external names
    std::set<std::string> readAttributes;  // User-defined attributes that an expression reads
    // Something other than a process that waits changes a signal after a time: a delayed
    // assignment, a timeout, or an attribute like 'delayed(5 ns)
    bool timedUpdates = false;
    std::shared_ptr<Declarations> declarations;  // What the names denote, once they are bound
    std::shared_ptr<const Metavalues> metavalues;  // Which of them may hold one, after that
};

//! Parse one design file and append its design units to the library
void parseFile(const V3VhdlNativeFile& file, DesignLibrary& library) VL_MT_DISABLED;

//! The literal that is the whole of a text, maybe with a sign, or the name of one. Null for
//! anything else.
ExprP parseLiteral(const std::string& text, FileLine* flp) VL_MT_DISABLED;

//! Give every name, operator, literal and call of the design its declaration and base type
void bindDesign(DesignLibrary& library) VL_MT_DISABLED;

}  // namespace vhdlnative

#endif  // Guard
