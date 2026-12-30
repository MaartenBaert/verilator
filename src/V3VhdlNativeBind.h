// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend: declarations and base types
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
// What a name, an operator or a literal can denote: declarations, each in a declarative region,
// and the base types they have. A base type is identified by its TypeDef. Subtypes and aliases of
// a type have the same one, and no name, value or bound takes part in it.
//
// The declarations of the standard packages come from a table (V3VhdlNativeStd.cpp), those of the
// source from the binder (V3VhdlNativeBind.cpp). Both use the same structures.
//
//*************************************************************************

#ifndef VERILATOR_V3VHDLNATIVEBIND_H_
#define VERILATOR_V3VHDLNATIVEBIND_H_

#include "config_build.h"
#include "verilatedos.h"

#include "V3VhdlNativeAst.h"

#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vhdlnative {

struct Declaration;
struct StdPackageTable;
class Region;

//! A base type
struct TypeDef final {
    enum Kind : uint8_t {
        ENUM,
        INTEGER,
        REAL,
        PHYSICAL,
        ARRAY,
        RECORD,
        ACCESS,
        FILE,
        GENERIC,  // A generic type in its own package or entity
        UNIVERSAL_INTEGER,
        UNIVERSAL_REAL
    } kind;
    std::string name;  // Folded
    std::string scope;  // The package that declares it, if any
    FileLine* flp = nullptr;  // Null for a standard package
    const Declaration* declp = nullptr;  // What declares it
    Region* regionp = nullptr;  // Where it is declared
    std::vector<const TypeDef*> indexes;  // ARRAY
    const TypeDef* elementp = nullptr;  // ARRAY: element, ACCESS, FILE: what it designates
    std::vector<std::pair<std::string, const TypeDef*>> fields;  // RECORD, see addField()
    std::unordered_map<std::string, std::size_t> fieldIndexes;  // The place of each by its name
    std::vector<std::string> literals;  // ENUM: names as declared, `'c'` for a character

    explicit TypeDef(Kind kind_)
        : kind{kind_} {}
    //! Add a record element. Whether its name is new.
    bool addField(const std::string& fieldName, const TypeDef* const typep) {
        fields.emplace_back(fieldName, typep);
        return fieldIndexes.emplace(fieldName, fields.size() - 1).second;
    }
    //! The place of a record element, or the number of them if there is none of this name
    std::size_t fieldIndex(const std::string& fieldName) const {
        const auto it = fieldIndexes.find(fieldName);
        return it == fieldIndexes.end() ? fields.size() : it->second;
    }
    bool isVector() const { return kind == ARRAY && indexes.size() == 1; }
    bool isComposite() const { return kind == ARRAY || kind == RECORD; }
    bool isInteger() const { return kind == INTEGER || kind == UNIVERSAL_INTEGER; }
    bool isReal() const { return kind == REAL || kind == UNIVERSAL_REAL; }
    bool isNumeric() const { return isInteger() || isReal(); }
    bool isUniversal() const { return kind == UNIVERSAL_INTEGER || kind == UNIVERSAL_REAL; }
    bool isDiscrete() const { return kind == ENUM || isInteger(); }
    bool isScalar() const { return isDiscrete() || isReal() || kind == PHYSICAL; }
    //! An enumeration with a character among its literals (IEEE 1076-2008 5.2.2.1)
    bool isCharacter() const {
        return kind == ENUM
               && std::any_of(literals.begin(), literals.end(),
                              [](const std::string& name) { return name[0] == '\''; });
    }
    //! What a string literal can have
    bool isString() const { return isVector() && elementp && elementp->isCharacter(); }
    //! Whether package STANDARD declares it under this name
    bool isPredefined(const char* standardName) const {
        return !flp && scope.empty() && name == standardName;
    }
    //! Its name for a message, as in `ieee.numeric_std.unsigned`
    std::string describe() const { return scope.empty() ? name : scope + "." + name; }
};

//! What a use of a name can denote
struct Declaration final {
    struct Formal final {
        // What a generic is. An object may have a generic type too.
        enum Kind : uint8_t { OBJECT, TYPE, SUBPROGRAM } kind = OBJECT;
        std::string name;  // Folded
        const TypeDef* typep = nullptr;  // Null if it is unknown, and for a subprogram
        const Declaration* declp = nullptr;  // SUBPROGRAM: as the generic clause declares it
        const Declaration* defaultp = nullptr;  // SUBPROGRAM: the default, if it has a name
        const Declaration* objectp = nullptr;  // OBJECT in the source: what it is inside
        FileLine* flp = nullptr;  // Null for a standard package
        FormalDecl::Class cls = FormalDecl::CONSTANT;
        PortMode mode = PortMode::IN;
        bool isFile = false;
        bool hasDefault = false;
        const Expr* initp = nullptr;  // The default, in a declaration of the source
        std::string defaultValue;  // Of an integer in the table: the literal or a constant
    };
    NameClass cls;
    std::string name;  // Folded; an operator without quotes
    FileLine* flp = nullptr;  // Null for a standard package
    // Type of an object, a literal or a unit, result of a function; TYPE: the type
    const TypeDef* typep = nullptr;
    std::vector<Formal> formals;  // FUNCTION, PROCEDURE; COMPONENT: ports; ENTITY: ports
    std::vector<Formal> generics;  // COMPONENT, ENTITY, PACKAGE
    bool implicit = false;  // A type declaration or package STANDARD declares it
    bool deferred = false;  // A constant whose value is in the package body
    bool standard = false;  // Of a standard package, or implicit
    bool generic = false;  // A subprogram that an instance gives
    const TypeDef* ofTypep = nullptr;  // The type whose declaration declares it implicitly
    const Declaration* aliasOfp = nullptr;  // The same thing under its own name
    const Declaration* partOfp = nullptr;  // An alias of an object or a part of it: that object
    bool converse = false;  // VIEW, an alias: it is the converse of that
    const Declaration* deferredp = nullptr;  // The deferred constant that it completes
    const Expr* initp = nullptr;  // CONSTANT: its value, once that is bound
    int64_t factor = 1;  // UNIT: the step units in it
    // An array: the first place where another index range with as many elements would matter
    FileLine* rangeUsep = nullptr;
    const ComponentDecl* componentp = nullptr;  // COMPONENT
    const SubprogramDecl* subprogramp = nullptr;  // In the source: its body, once that is bound
    std::string package;  // Table: the package, without its library
    // Table: the function that this one is another name of, and how the bounds of its result
    // follow from the operands (see V3VhdlNativeStd.h)
    std::string implementation;
    std::string bounds;
    Region* regionp = nullptr;  // PACKAGE, or the region of a subprogram, process or block
    const Region* inp = nullptr;  // Where the source declares it
    const Declaration* templatep = nullptr;  // Of an instance: the one of the generic package

    Declaration(NameClass cls_, std::string name_)
        : cls{cls_}
        , name{std::move(name_)} {}
    bool isSubprogram() const { return cls == NameClass::FUNCTION || cls == NameClass::PROCEDURE; }
    bool isOverloadable() const { return isSubprogram() || cls == NameClass::LITERAL; }
    bool isObject() const {
        return cls == NameClass::CONSTANT || cls == NameClass::SIGNAL || cls == NameClass::VARIABLE
               || cls == NameClass::FILE;
    }
    //! What it is, without the names it has
    const Declaration* targetp() const { return aliasOfp ? aliasOfp->targetp() : this; }
    bool sameProfile(const Declaration& other) const;
    //! Neither can be visible within the scope of the other (IEEE 1076-2008 12.3)
    bool isHomograph(const Declaration& other) const {
        return !isOverloadable() || !other.isOverloadable() || sameProfile(other);
    }
    //! For a message, as in `function "+"(unsigned, natural) return unsigned`
    std::string describe() const;
};

using DeclarationList = std::vector<const Declaration*>;

//! Declarations by their profiles
class ProfileSet final {
    struct Hash final {
        std::size_t operator()(const Declaration* declp) const;
    };
    struct Equal final {
        bool operator()(const Declaration* ap, const Declaration* bp) const {
            return ap->sameProfile(*bp);
        }
    };
    std::unordered_set<const Declaration*, Hash, Equal> m_set;

public:
    void add(const Declaration* declp) { m_set.insert(declp); }
    //! Whether it has one with the same profile
    bool contains(const Declaration* declp) const { return !m_set.empty() && m_set.count(declp); }
};

//! Owns the declarations, types and regions of a design
class Declarations final {
    std::deque<TypeDef> m_types;  // Those of all regions
    std::deque<Declaration> m_decls;  // Those of all regions
    std::deque<std::unique_ptr<Region>> m_regions;  // All, in the order of their creation
    std::map<std::string, Region*> m_standard;  // Regions of the standard packages

public:
    TypeDef* newType(TypeDef::Kind kind) {
        m_types.emplace_back(kind);
        return &m_types.back();
    }
    Declaration* newDecl(NameClass cls, const std::string& name) {
        m_decls.emplace_back(cls, name);
        return &m_decls.back();
    }
    Region* newRegion(const std::string& name, Region* parentp);
    //! The region of a standard package, or null
    Region* standardp(const std::string& name);
    //! A new instance of a standard package, such as fixed_generic_pkg
    Region* newStandardp(const std::string& name, const std::string& instance);
    //! The base type of this name in package STANDARD
    const TypeDef* predefinedp(const std::string& name);
    const TypeDef* universalIntegerp() { return predefinedp("universal_integer"); }
    const TypeDef* universalRealp() { return predefinedp("universal_real"); }
};

//! Types that the lowering makes itself
struct StandardTypes final {
    const TypeDef *booleanp, *bitp, *characterp, *severityp, *integerp, *realp, *timep, *stringp;
    const TypeDef *logicp, *sfixedp, *ufixedp;
    explicit StandardTypes(Declarations& all);
};

//! A declarative region: the declarations of each name, those of a standard package as they are
//! asked for, and the operations that its types have implicitly
class Region final {
    Declarations& m_all;  // Owns this region
    const StdPackageTable* m_tablep = nullptr;  // A standard package, declared as it is used
    std::unordered_map<std::string, DeclarationList> m_decls;
    // The types it declares, and for each name the number of them whose operations are declared
    std::vector<const TypeDef*> m_types;
    std::unordered_map<std::string, std::size_t> m_operations;
    // Types of other regions that have an alias here, and for each name how many of them gave
    // their literals, units and operations of that name
    std::vector<const TypeDef*> m_aliased;
    std::unordered_map<std::string, std::size_t> m_borrowed;
    std::unordered_set<const Declaration*> m_borrowedps;

    void declareStandard(const std::string& name);
    void declareImplicit(const std::string& name);
    const TypeDef* standardTypep(const std::string& mark);

public:
    const std::string name;  // Of the package, subprogram, block or process
    Region* const parentp;  // The region around it
    // The declaration of this package body, or the entity of this architecture: one region with
    // it, in which nothing can be declared twice
    Region* extendsp = nullptr;
    struct Use final {  // A use clause
        Region* regionp;
        std::string name;  // The one name it makes visible, or empty for all
        const Declaration* unitp;  // The package itself, if that is what it makes visible
        const TypeDef* typep;  // The type of that name, which comes with its operations
        std::string library;  // `use library.all;`: all units of this one are visible
    };
    std::vector<Use> uses;
    std::vector<std::string> libraries;  // The names that library clauses declare
    const Declaration* packagep = nullptr;  // The package that this is the region of
    std::map<std::string, bool> pending;  // Names whose declaration has not ended yet
    std::unordered_set<std::string> later;  // All names of its declarative part, for a message
    // Lookups with their results, until something is declared here
    std::unordered_map<std::string, DeclarationList> visible;
    // What the use clauses of this region and those around it make visible, if it has any
    std::unordered_map<std::string, DeclarationList> used;

    Region(Declarations& all, const std::string& name_, Region* parentp_)
        : m_all{all}
        , name{name_}
        , parentp{parentp_} {}
    void fillFrom(const StdPackageTable* tablep) { m_tablep = tablep; }
    void declare(const Declaration* declp) {
        m_decls[declp->name].push_back(declp);
        visible.erase(declp->name);
    }
    void addType(const TypeDef* typep) {
        m_types.push_back(typep);
        visible.clear();
    }
    //! An alias of a type is one of its literals, units and operations too (IEEE 1076-2008 6.6.3)
    void addAliased(const TypeDef* typep) {
        if (typep->regionp == this) return;
        m_aliased.push_back(typep);
        visible.clear();
    }
    const std::vector<const TypeDef*>& aliased() const { return m_aliased; }
    //! Whether it is here only because of an alias of its type
    bool isBorrowed(const Declaration* declp) const { return m_borrowedps.count(declp); }
    //! The literals, units and operations of a type that is declared here, under one name
    DeclarationList operationsOf(const TypeDef* typep, const std::string& name);
    void use(const Use& use) {
        uses.push_back(use);
        visible.clear();
        used.clear();
    }
    void addLibrary(const std::string& libraryName) {
        libraries.push_back(libraryName);
        visible.erase(libraryName);
    }
    //! What it declares under a name, in source order
    const DeclarationList& declared(const std::string& name);
    const std::unordered_map<std::string, DeclarationList>& all() const { return m_decls; }
    const std::vector<const TypeDef*>& types() const { return m_types; }
    bool isStandard() const { return m_tablep; }
    //! The one of the specification if this is a package body
    const Region* specp() const { return extendsp ? extendsp : this; }
    VL_UNCOPYABLE(Region);
};

//! Which declarations a '-' or another metavalue may reach. A signal or a variable has two states,
//! so a '-' in it is lost, and an operator that gives it a meaning has to refuse it. The binder
//! reports each value that it binds for an object, an element or a result. The calls of a
//! subprogram and the instances of an entity are not told apart.
class Metavalues final {
public:
    // What a value may hold, as bits
    static constexpr uint8_t DONT_CARE = 1;  // '-'
    static constexpr uint8_t UNKNOWN = 2;  // 'U', 'X', 'W' or 'Z'
    static constexpr uint8_t ANY = DONT_CARE | UNKNOWN;  // It is not known what it holds
    static constexpr uint8_t WEAK_ONE = 4;  // 'H', no metavalue but lost as well
    //! A declaration, an element of a record type, or a function for its result
    using Carrier = const void*;

private:
    std::unordered_map<Carrier, uint8_t> m_held;
    std::unordered_map<Carrier, std::vector<Carrier>> m_next;  // What each one is given to
    std::unordered_map<const Declaration*, const Expr*> m_aliases;  // What each one renames

    static Carrier carrierOf(const Declaration& decl);
    uint8_t ofType(const TypeDef* typep) const;
    //! What an unknown target got, which may be any
    Carrier anywhere() const { return this; }
    uint8_t heldBy(Carrier carrier) const;
    uint8_t held(const Expr& expr) const;
    template <typename T_Func>
    void parts(const Expr& expr, const T_Func& func) const;
    void give(Carrier to, const Expr& value);

public:
    static bool canHold(const TypeDef* typep);
    void rename(const Declaration& alias, const Expr& name) { m_aliases[&alias] = &name; }
    //! An object or the result of a function gets a value
    void give(const Declaration& to, const Expr& value);
    //! An element of a record gets it
    void give(const TypeDef& record, std::size_t field, const Expr& value);
    //! What a target names gets a value
    void assign(const Expr& target, const Expr& value);
    //! What a target names gets the value of an object, or of a function
    void assign(const Expr& target, const Declaration& from);
    //! What a target names gets a value from elsewhere, such as a file
    void assignUnknown(const Expr& target);
    //! An object gets the value of another one
    void pass(const Declaration& from, const Declaration& to) {
        m_next[carrierOf(from)].push_back(carrierOf(to));
    }
    //! Follow the values, once all are given
    void spread();

    //! What the value of a bound expression may hold
    uint8_t of(const Expr& expr) const { return held(expr) & ANY; }
    //! Whether it may hold an 'H', as far as that is known
    bool isWeakOne(const Expr& expr) const { return held(expr) & WEAK_ONE; }
    //! What an object may hold, or an element of it
    uint8_t of(const Declaration& decl) const;
};

//! Write a call of `decl` as what it is, now that this is known: a predefined operator as UNARY or
//! BINARY, any other function or procedure as CALL, under the name of its declaration
void rewriteCall(Expr& expr, const Declaration& decl) VL_MT_DISABLED;
//! The value of a bound physical literal in step units. False after a message.
bool physicalValue(const Expr& expr, int64_t& out) VL_MT_DISABLED;

}  // namespace vhdlnative

#endif  // Guard
