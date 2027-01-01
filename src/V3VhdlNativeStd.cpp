// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend: declarations of the standard packages and of types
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
// Declarative regions. What a standard package declares under a name is read from the table when
// the name is first looked up, and so are the operations that a type has implicitly.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlNativeStd.h"

#include "V3VhdlNativeBind.h"
#include "V3VhdlNativeStdTable.h"

#include <cstring>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace vhdlnative {

//######################################################################
// The table

const char* StdPackageTable::find(const std::string& entry) const {
    const StdEntry* const endp = entries + count;
    const StdEntry* const foundp
        = std::lower_bound(entries, endp, entry, [](const StdEntry& a, const std::string& b) {
              return std::strcmp(a.name, b.c_str()) < 0;
          });
    return foundp != endp && entry == foundp->name ? foundp->decls : nullptr;
}

const StdPackageTable* StdPackageTable::findPackage(const std::string& package) {
    for (const StdPackageTable& table : s_packages) {
        if (package == table.name) return &table;
    }
    return nullptr;
}

//! The words of an entry. A character literal may be a blank or a bar.
class EntryReader final {
    const char* m_cp;  // The rest of the entry

public:
    explicit EntryReader(const char* textp)
        : m_cp{textp} {}
    //! The next word of the declaration, or an empty string at its end
    std::string word() {
        if (*m_cp == ' ') ++m_cp;
        const char* const startp = m_cp;
        if (m_cp[0] == '\'' && m_cp[1] && m_cp[2] == '\'') {
            m_cp += 3;
        } else {
            while (*m_cp && *m_cp != ' ' && *m_cp != '|') ++m_cp;
        }
        return {startp, m_cp};
    }
    bool nextDecl() {
        if (*m_cp != '|') return false;
        ++m_cp;
        return true;
    }
};

//######################################################################
// Declarations

bool Declaration::sameProfile(const Declaration& other) const {
    return typep == other.typep
           && std::equal(formals.begin(), formals.end(), other.formals.begin(),
                         other.formals.end(),
                         [](const Formal& a, const Formal& b) { return a.typep == b.typep; });
}

std::size_t ProfileSet::Hash::operator()(const Declaration* const declp) const {
    std::size_t out = std::hash<const TypeDef*>{}(declp->typep);
    for (const Declaration::Formal& formal : declp->formals) {
        out = out * 31 + std::hash<const TypeDef*>{}(formal.typep);
    }
    return out;
}

std::string Declaration::describe() const {
    const auto typeName = [](const TypeDef* const defp) { return defp ? defp->name : "?"; };
    std::string out;
    switch (cls) {
    case NameClass::FUNCTION: out = "function "; break;
    case NameClass::PROCEDURE: out = "procedure "; break;
    case NameClass::LITERAL: out = "literal "; break;
    case NameClass::TYPE: out = "type "; break;
    case NameClass::COMPONENT: out = "component "; break;
    case NameClass::PACKAGE: out = "package "; break;
    case NameClass::LABEL: out = "label "; break;
    case NameClass::LIBRARY: out = "library "; break;
    case NameClass::UNIT: out = "unit "; break;
    default: break;
    }
    const bool op = isSubprogram() && !std::isalpha(static_cast<unsigned char>(name[0]));
    out += op ? "\"" + name + "\"" : name;
    if (isSubprogram()) {
        const char* sep = "(";
        for (const Formal& formal : formals) {
            out += sep + typeName(formal.typep);
            sep = ", ";
        }
        if (!formals.empty()) out += ")";
        if (typep) out += " return " + typeName(typep);
    } else if (cls == NameClass::LITERAL) {
        out += " of " + typeName(typep);
    }
    return out;
}

Region* Declarations::newRegion(const std::string& name, Region* const parentp) {
    m_regions.emplace_back(new Region{*this, name, parentp});
    return m_regions.back().get();
}

Region* Declarations::newStandardp(const std::string& name, const std::string& instance) {
    const StdPackageTable* const tablep = StdPackageTable::findPackage(name);
    if (!tablep) return nullptr;
    Region* const regionp = newRegion(instance, nullptr);
    regionp->fillFrom(tablep);
    return regionp;
}

Region* Declarations::standardp(const std::string& name) {
    const auto pair = m_standard.emplace(name, nullptr);
    if (pair.second) pair.first->second = newStandardp(name, name);
    return pair.first->second;
}

const TypeDef* Declarations::predefinedp(const std::string& name) {
    for (const Declaration* const declp : standardp("standard")->declared(name)) {
        if (declp->cls == NameClass::TYPE) return declp->typep;
    }
    return nullptr;
}

static const TypeDef* packageTypep(Declarations& all, const char* package, const char* name) {
    for (const Declaration* const declp : all.standardp(package)->declared(name)) {
        if (declp->cls == NameClass::TYPE) return declp->typep;
    }
    v3fatalSrc("Type '" << name << "' is missing in the table");
    return nullptr;
}

StandardTypes::StandardTypes(Declarations& all)
    : booleanp{all.predefinedp("boolean")}
    , bitp{all.predefinedp("bit")}
    , characterp{all.predefinedp("character")}
    , severityp{all.predefinedp("severity_level")}
    , fileKindp{all.predefinedp("file_open_kind")}
    , fileStatusp{all.predefinedp("file_open_status")}
    , integerp{all.predefinedp("integer")}
    , realp{all.predefinedp("real")}
    , timep{all.predefinedp("time")}
    , stringp{all.predefinedp("string")}
    , logicp{packageTypep(all, "std_logic_1164", "std_ulogic")}
    , sfixedp{packageTypep(all, "fixed_pkg", "unresolved_sfixed")}
    , ufixedp{packageTypep(all, "fixed_pkg", "unresolved_ufixed")} {}

//######################################################################
// Regions of standard packages

const TypeDef* Region::standardTypep(const std::string& mark) {
    const std::size_t dot = mark.find('.');
    if (dot != std::string::npos) {
        std::string package = mark.substr(0, dot);
        // The formal package of float_generic_pkg; its instance float_pkg has this one
        if (package == "fixed_generic_pkg") package = "fixed_pkg";
        return m_all.standardp(package)->standardTypep(mark.substr(dot + 1));
    }
    for (const Declaration* const declp : declared(mark)) {
        if (declp->cls == NameClass::TYPE) return declp->typep;
    }
    Region* const standardp = m_all.standardp("standard");
    UASSERT(this != standardp, "Type '" << mark << "' is missing in the table");
    return standardp->standardTypep(mark);
}

void Region::declareStandard(const std::string& entry) {
    DeclarationList& list = m_decls[entry];
    if (std::string{m_tablep->name} == "standard"
        && (entry == "universal_integer" || entry == "universal_real")) {
        TypeDef* const defp = m_all.newType(
            entry == "universal_real" ? TypeDef::UNIVERSAL_REAL : TypeDef::UNIVERSAL_INTEGER);
        defp->name = entry;
        Declaration* const declp = m_all.newDecl(NameClass::TYPE, entry);
        defp->declp = declp;
        declp->typep = defp;
        declp->standard = true;
        list.push_back(declp);
        return;
    }
    const char* const textp = m_tablep->find(entry);
    if (!textp) return;
    EntryReader reader{textp};
    do {
        const char kind = reader.word()[0];
        static const std::map<char, NameClass> classes
            = {{'T', NameClass::TYPE},     {'S', NameClass::TYPE},     {'L', NameClass::LITERAL},
               {'U', NameClass::UNIT},     {'C', NameClass::CONSTANT}, {'O', NameClass::FILE},
               {'F', NameClass::FUNCTION}, {'P', NameClass::PROCEDURE}};
        Declaration* const declp = m_all.newDecl(classes.at(kind), entry);
        declp->standard = true;
        declp->package = m_tablep->name;
        if (kind == 'T') {
            static const std::map<std::string, TypeDef::Kind> kinds
                = {{"enum", TypeDef::ENUM},     {"integer", TypeDef::INTEGER},
                   {"real", TypeDef::REAL},     {"physical", TypeDef::PHYSICAL},
                   {"array", TypeDef::ARRAY},   {"record", TypeDef::RECORD},
                   {"access", TypeDef::ACCESS}, {"file", TypeDef::FILE}};
            TypeDef* const defp = m_all.newType(kinds.at(reader.word()));
            defp->name = entry;
            defp->declp = declp;
            defp->regionp = this;
            if (std::string{m_tablep->name} != "standard") defp->scope = name;
            declp->typep = defp;
            list.push_back(declp);  // Its literals and operations refer to it
            for (std::string word = reader.word(); !word.empty(); word = reader.word()) {
                const std::size_t colon = word.find(':');
                if (defp->kind == TypeDef::ENUM) {
                    defp->literals.push_back(word);
                } else if (defp->kind == TypeDef::RECORD) {
                    defp->addField(word.substr(0, colon), standardTypep(word.substr(colon + 1)));
                } else if (defp->kind == TypeDef::ARRAY && defp->indexes.empty()) {
                    defp->indexes.push_back(standardTypep(word));
                } else if (defp->kind != TypeDef::PHYSICAL) {
                    defp->elementp = standardTypep(word);
                }
            }
            continue;
        }
        if (!declp->isSubprogram()) {
            declp->typep = standardTypep(reader.word());
            for (const TimeUnit& timeUnit : TIME_UNITS) {
                if (kind == 'U' && entry == timeUnit.name) declp->factor = timeUnit.factor;
            }
            list.push_back(declp);
            continue;
        }
        // Those of STANDARD belong to its types, so an explicit one in another package hides them
        declp->implicit = std::string{m_tablep->name} == "standard";
        declp->implementation = reader.word();
        if (declp->implementation == "-") declp->implementation.clear();
        const std::string result = reader.word();
        if (result != "-") declp->typep = standardTypep(result);
        declp->bounds = reader.word();
        for (std::string word = reader.word(); !word.empty(); word = reader.word()) {
            Declaration::Formal formal;
            std::size_t pos = 0;
            for (; !std::isalpha(static_cast<unsigned char>(word[pos])); ++pos) {
                switch (word[pos]) {
                case '?': formal.hasDefault = true; break;
                case '>': formal.mode = PortMode::OUTPUT; break;
                case '*': formal.mode = PortMode::INOUT; break;
                case '$': formal.cls = FormalDecl::SIGNAL; break;
                case '#': formal.isFile = true; break;
                default: v3fatalSrc("Unknown flag in the table of standard packages");
                }
            }
            const std::size_t colon = word.find(':');
            const std::size_t equal = word.find('=');
            formal.name = word.substr(pos, colon - pos);
            formal.typep = standardTypep(word.substr(colon + 1, equal - colon - 1));
            if (equal != std::string::npos) formal.defaultValue = word.substr(equal + 1);
            if (formal.cls == FormalDecl::CONSTANT && formal.mode != PortMode::INPUT) {
                formal.cls = FormalDecl::VARIABLE;
            }
            declp->formals.push_back(std::move(formal));
        }
        list.push_back(declp);
    } while (reader.nextDecl());
}

const DeclarationList& Region::declared(const std::string& entry) {
    if (m_tablep && !m_decls.count(entry)) declareStandard(entry);
    declareImplicit(entry);
    DeclarationList& list = m_decls[entry];
    if (m_aliased.empty()) return list;
    for (std::size_t& done = m_borrowed[entry]; done < m_aliased.size(); ++done) {
        const TypeDef* const typep = m_aliased[done];
        if (!typep->regionp) continue;
        for (const Declaration* const declp : typep->regionp->operationsOf(typep, entry)) {
            if (m_borrowedps.insert(declp).second) list.push_back(declp);
        }
    }
    return list;
}

DeclarationList Region::operationsOf(const TypeDef* const typep, const std::string& entry) {
    const DeclarationList& list = declared(entry);
    DeclarationList out;
    for (const Declaration* const declp : list) {
        const bool value = declp->cls == NameClass::LITERAL || declp->cls == NameClass::UNIT;
        // An explicit declaration that hides an implicit one takes its place
        const bool operation
            = declp->ofTypep == typep
              || (declp->isSubprogram() && !declp->implicit
                  && std::any_of(list.begin(), list.end(), [&](const Declaration* const p) {
                         return p->ofTypep == typep && p->sameProfile(*declp);
                     }));
        if (value ? declp->typep == typep : operation) out.push_back(declp);
    }
    return out;
}

//######################################################################
// Operations that a type declaration declares implicitly (IEEE 1076-2008 5.2.6, 5.3.2.4, 5.4.3,
// 5.5.2 and 9.2)

void Region::declareImplicit(const std::string& op) {
    static const std::set<std::string> names{
        "=",       "/=",      "<",         "<=",         ">",         ">=",         "?=",
        "?/=",     "?<",      "?<=",       "?>",         "?>=",       "+",          "-",
        "*",       "/",       "&",         "**",         "??",        "mod",        "rem",
        "abs",     "and",     "or",        "nand",       "nor",       "xor",        "xnor",
        "not",     "sll",     "srl",       "sla",        "sra",       "rol",        "ror",
        "minimum", "maximum", "to_string", "deallocate", "file_open", "file_close", "read",
        "write",   "endfile", "flush"};
    if (!names.count(op)) return;
    if (m_tablep && m_types.empty()) {
        EntryReader reader{m_tablep->types};
        for (std::string mark = reader.word(); !mark.empty(); mark = reader.word()) {
            m_types.push_back(standardTypep(mark));
        }
        if (std::string{m_tablep->name} == "standard") {
            m_types.push_back(standardTypep("universal_integer"));
            m_types.push_back(standardTypep("universal_real"));
        }
    }
    std::size_t& done = m_operations[op];
    if (done == m_types.size()) return;
    DeclarationList& list = m_decls[op];
    const TypeDef* const booleanp = m_all.predefinedp("boolean");
    const TypeDef* const integerp = m_all.predefinedp("integer");
    const TypeDef* const realp = m_all.predefinedp("real");
    const TypeDef* const stringp = m_all.predefinedp("string");
    const auto is = [&op](std::initializer_list<const char*> ops) {
        return std::any_of(ops.begin(), ops.end(),
                           [&op](const char* textp) { return op == textp; });
    };
    const bool equality = is({"=", "/="});
    const bool ordering = is({"<", "<=", ">", ">="});
    const bool matching = is({"?=", "?/="});
    const bool matchingOrder = is({"?<", "?<=", "?>", "?>="});
    const bool logical = is({"and", "or", "nand", "nor", "xor", "xnor"});
    const bool shift = is({"sll", "srl", "sla", "sra", "rol", "ror"});
    const bool extreme = is({"minimum", "maximum"});
    for (; done < m_types.size(); ++done) {
        const TypeDef* const typep = m_types[done];
        const auto add
            = [&](std::initializer_list<const TypeDef*> formals, const TypeDef* const resultp) {
                  Declaration* const declp
                      = m_all.newDecl(resultp ? NameClass::FUNCTION : NameClass::PROCEDURE, op);
                  declp->implicit = declp->standard = true;
                  declp->generic = typep->kind == TypeDef::GENERIC;
                  declp->ofTypep = typep;
                  declp->flp = typep->flp;
                  declp->typep = resultp;
                  if (logical || shift || op == "not") declp->bounds = "=1";
                  if (op == "to_string") declp->bounds = "1<n";
                  static const char* const formalNames[] = {"l", "r", "x", "y"};
                  for (const TypeDef* const formalp : formals) {
                      Declaration::Formal formal;
                      formal.name = formalNames[declp->formals.size()];
                      formal.typep = formalp;
                      declp->formals.push_back(std::move(formal));
                  }
                  list.push_back(declp);
                  return declp;
              };
        const TypeDef* const elementp = typep->elementp;
        const auto isLogic = [](const TypeDef* const defp) {
            return defp && (defp->name == "bit" && defp->scope.empty() && !defp->flp);
        };
        const auto isBoolean = [&](const TypeDef* const defp) { return defp == booleanp; };
        const auto isStdLogic = [](const TypeDef* const defp) {
            return defp && defp->name == "std_ulogic" && defp->scope == "std_logic_1164"
                   && !defp->flp;
        };
        if (equality && typep->kind != TypeDef::FILE) add({typep, typep}, booleanp);
        const bool ordered
            = typep->isScalar() || (typep->isVector() && elementp && elementp->isDiscrete());
        if (ordering && ordered) add({typep, typep}, booleanp);
        if (extreme && ordered) add({typep, typep}, typep);
        if (extreme && typep->isVector() && elementp && elementp->isScalar()) {
            add({typep}, elementp);
        }
        if (op == "to_string" && (typep->isScalar() || typep->isString()) && typep != stringp) {
            add({typep}, stringp);
        }
        switch (typep->kind) {
        case TypeDef::ENUM:
            if (isLogic(typep) || isBoolean(typep)) {
                if (logical) add({typep, typep}, typep);
                if (op == "not") add({typep}, typep);
            }
            if (isLogic(typep) && op == "??") add({typep}, booleanp);
            if ((isLogic(typep) || isStdLogic(typep)) && (matching || matchingOrder)) {
                add({typep, typep}, typep);
            }
            break;
        case TypeDef::INTEGER:
        case TypeDef::UNIVERSAL_INTEGER:
        case TypeDef::REAL:
        case TypeDef::UNIVERSAL_REAL:
            if (is({"+", "-", "abs"})) add({typep}, typep);
            if (is({"+", "-", "*", "/"})) add({typep, typep}, typep);
            if (is({"mod", "rem"}) && typep->isInteger()) add({typep, typep}, typep);
            if (op == "**") add({typep, integerp}, typep);
            if (typep->kind == TypeDef::UNIVERSAL_REAL) {
                const TypeDef* const universalp = m_all.universalIntegerp();
                if (op == "*") {
                    add({typep, universalp}, typep);
                    add({universalp, typep}, typep);
                }
                if (op == "/") add({typep, universalp}, typep);
            }
            break;
        case TypeDef::PHYSICAL:
            if (is({"+", "-", "abs"})) add({typep}, typep);
            if (is({"+", "-", "mod", "rem"})) add({typep, typep}, typep);
            if (op == "*") {
                add({typep, integerp}, typep);
                add({typep, realp}, typep);
                add({integerp, typep}, typep);
                add({realp, typep}, typep);
            }
            if (op == "/") {
                add({typep, integerp}, typep);
                add({typep, realp}, typep);
                add({typep, typep}, m_all.universalIntegerp());
            }
            break;
        case TypeDef::ARRAY:
            if (!typep->isVector()) break;
            if (op == "&" && elementp) {
                add({typep, typep}, typep);
                add({typep, elementp}, typep);
                add({elementp, typep}, typep);
                add({elementp, elementp}, typep);
            }
            if (isLogic(elementp) || isBoolean(elementp)) {
                if (logical) {
                    add({typep, typep}, typep);
                    add({typep, elementp}, typep);
                    add({elementp, typep}, typep);
                    add({typep}, elementp);
                }
                if (op == "not") add({typep}, typep);
                if (shift) add({typep, integerp}, typep);
            }
            if (matching && (isLogic(elementp) || isStdLogic(elementp))) {
                add({typep, typep}, elementp);
            }
            break;
        case TypeDef::ACCESS:
            if (op == "deallocate") {
                Declaration* const declp = add({typep}, nullptr);
                declp->formals[0].cls = FormalDecl::VARIABLE;
                declp->formals[0].mode = PortMode::INOUT;
            }
            break;
        case TypeDef::FILE: {
            const TypeDef* const kindp = m_all.predefinedp("file_open_kind");
            const auto file = [&](std::initializer_list<const TypeDef*> formals,
                                  const TypeDef* const resultp, const std::size_t position) {
                Declaration* const declp = add(formals, resultp);
                declp->formals[position].isFile = true;
                return declp;
            };
            const auto output = [](Declaration* const declp, const std::size_t position) {
                declp->formals[position].cls = FormalDecl::VARIABLE;
                declp->formals[position].mode = PortMode::OUTPUT;
            };
            if (op == "file_open") {
                file({typep, stringp, kindp}, nullptr, 0)->formals[2].hasDefault = true;
                Declaration* const declp = file(
                    {m_all.predefinedp("file_open_status"), typep, stringp, kindp}, nullptr, 1);
                declp->formals[3].hasDefault = true;
                output(declp, 0);
            }
            if (is({"file_close", "flush"})) file({typep}, nullptr, 0);
            if (op == "endfile") file({typep}, booleanp, 0);
            if (op == "write") file({typep, elementp}, nullptr, 0);
            if (op == "read") {
                output(file({typep, elementp}, nullptr, 0), 1);
                if (elementp && elementp->isVector()) {
                    Declaration* const declp = file({typep, elementp, integerp}, nullptr, 0);
                    output(declp, 1);
                    output(declp, 2);
                }
            }
            break;
        }
        case TypeDef::RECORD:
        case TypeDef::GENERIC: break;
        }
    }
}

}  // namespace vhdlnative
