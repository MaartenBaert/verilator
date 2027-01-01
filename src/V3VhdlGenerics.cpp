// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Generics of VHDL entities set from Verilog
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

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlGenerics.h"

#include "V3File.h"
#include "V3Global.h"
#include "V3Stats.h"
#include "V3VhdlCopy.h"
#include "V3VhdlLink.h"

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <memory>
#include <set>
#include <sstream>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace {

using Value = V3VhdlGenerics::Value;
using Variant = V3VhdlGenerics::Variant;

// STATE
std::map<std::string, Variant> s_variants;  // By the line in the list
std::set<const AstNodeModule*> s_variantps;  // Their modules
std::map<const AstNodeModule*, std::string> s_standInps;  // To the name of the entity
std::map<std::string, Variant> s_missing;  // What V3Param needs and is not in s_variants
bool s_failed = false;  // An instance has no module
int s_errorsBefore = 0;  // Number of errors that cannot give a generic a wrong value

//######################################################################
// The list as text: a line for each entity, with its name and then `generic=value`

//! A constant as text for the list, which tells its width and sign, or that it is a number
std::string textOf(const AstConst* constp) {
    const V3Number& num = constp->num();
    const bool isSigned = constp->dtypep()->isSigned();  // The number may have lost it
    if (num.isDouble()) {
        std::ostringstream out;
        out.precision(17);
        out << num.toDouble();
        const std::string text = out.str();
        return text.find_first_of(".en") == std::string::npos ? text + ".0" : text;
    }
    if (num.isString() || num.isFromString()) {
        std::string out = "\"";
        for (const unsigned char c : num.toString()) {
            if (c == '"' || c == '\\' || c < ' ' || c > '~') {
                static const char* const digits = "0123456789abcdef";
                out += {'\\', 'x', digits[c >> 4], digits[c & 15]};
            } else {
                out += static_cast<char>(c);
            }
        }
        return out + '"';
    }
    if (num.isAnyXZ()) return num.ascii(true, true);
    // An integer: whether an expression had an unsized number in it is not kept
    if (isSigned && num.width() == 32) return std::to_string(num.toSInt());
    if (num.autoExtend()) return num.isEqZero() ? "'0" : "'1";
    return std::to_string(num.width()) + "'" + (isSigned ? "sh" : "h") + num.ascii(false, true);
}

std::string lineOf(const Variant& variant) {
    std::string line = variant.entity;
    for (const auto& entry : variant.values) line += ' ' + entry.first + '=' + entry.second.text;
    return line;
}

//! Whether textOf could give that, which is what the frontend can read
bool isValue(const std::string& text) {
    static const char* const decimal = "0123456789";
    if (text[0] == '"') {
        if (text.size() < 2 || text.back() != '"') return false;
        for (std::size_t i = 1; i + 1 < text.size(); ++i) {
            if (text[i] == '"') return false;
            if (text[i] != '\\') continue;
            if (i + 4 >= text.size() || text[i + 1] != 'x' || !std::isxdigit(text[i + 2])
                || !std::isxdigit(text[i + 3])) {
                return false;
            }
            i += 3;
        }
        return true;
    }
    if (text == "'0" || text == "'1") return true;
    std::size_t pos = text.find('\'');
    if (pos != std::string::npos) {
        if (!pos || pos > 7 || text[0] == '0' || text.find_first_not_of(decimal) != pos)
            return false;
        if (text[++pos] == 's') ++pos;
        if (pos + 1 >= text.size() || (text[pos] != 'h' && text[pos] != 'b')) return false;
        const char* const digits = text[pos] == 'h' ? "0123456789abcdefxz" : "01xz";
        return text.find_first_not_of(digits, pos + 1) == std::string::npos;
    }
    char* endp;
    errno = 0;
    const double value = std::strtod(text.c_str(), &endp);
    // A number that is close to zero gives ERANGE too, but not one that cannot be read
    if (*endp || text.find_first_not_of("0123456789+-.einfa") != std::string::npos
        || (errno == ERANGE && std::isinf(value))) {
        return false;
    }
    return text.find_first_of(".en") != std::string::npos
           || (value >= std::numeric_limits<int32_t>::min()
               && value <= std::numeric_limits<int32_t>::max());
}

//! What a line stands for, or something without a name if it is not valid
Variant parseLine(const std::string& line, FileLine* flp) {
    Variant out;
    out.flp = flp;
    std::size_t pos = line.find(' ');
    const std::string entity = line.substr(0, pos);
    while (pos != std::string::npos) {
        const std::size_t name = line.find_first_not_of(' ', pos);
        if (name == std::string::npos) break;
        const std::size_t begin = line.find('=', name) + 1;
        if (!begin || begin == line.size() || line[begin] == ' ') return {};
        // A space in a string does not end the value
        const std::size_t close = line[begin] == '"' ? line.find('"', begin + 1) : begin;
        if (close == std::string::npos) return {};
        pos = line.find(' ', close);
        const std::string value = line.substr(begin, pos - begin);
        if (!isValue(value)) return {};
        out.values[line.substr(name, begin - 1 - name)] = {value, flp};
    }
    out.entity = entity;
    return out;
}

void readList(const std::string& filename) {
    const std::unique_ptr<std::ifstream> ifsp{V3File::new_ifstream(filename)};
    if (!*ifsp) {
        FileLine* const flp = new FileLine{FileLine::commandLineFilename()};
        flp->v3error("Cannot open the file of --vhdl-instances: " << filename);
        return;
    }
    std::string line;
    for (int lineno = 1; std::getline(*ifsp, line); ++lineno) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        FileLine* const flp = new FileLine{filename};
        flp->lineno(lineno);
        Variant variant = parseLine(line, flp);
        if (variant.entity.empty()) {
            flp->v3error("Syntax error in the file of --vhdl-instances: " << line);
            continue;
        }
        s_variants.emplace(lineOf(variant), variant);
    }
}

void writeList(const std::string& filename) {
    const std::unique_ptr<std::ofstream> ofsp{V3File::new_ofstream(filename)};
    if (ofsp->fail()) v3fatal("Can't write file: " << filename);
    *ofsp << "# VHDL entities with the generics that Verilog sets, for --vhdl-instances\n";
    for (const auto& entry : s_variants) {
        if (entry.second.used) *ofsp << entry.first << '\n';
    }
}

//######################################################################
// Copies of the process

#ifndef _WIN32

std::unique_ptr<V3VhdlCopy> s_copyp;  // The last one

//! Where the instances that may need another list are, so that messages can show their lines
class Places final {
    std::map<std::string, FileLine*> m_flps;  // By what textOf gives

public:
    Places() {
        v3Global.rootp()->foreach([&](const AstNode* nodep) {
            if (VN_IS(nodep, Cell) || VN_IS(nodep, Pin) || VN_IS(nodep, DefParam)) {
                m_flps.emplace(textOf(nodep->fileline()), nodep->fileline());
            }
        });
    }
    static std::string textOf(const FileLine* flp) {
        return std::to_string(flp->lineno()) + ' ' + std::to_string(flp->firstColumn()) + ' '
               + std::to_string(flp->lastColumn()) + ' ' + flp->filename();
    }
    FileLine* find(const std::string& text) {
        FileLine*& flpr = m_flps[text];
        if (!flpr) {  // In a file that only the copy has read
            std::istringstream in{text};
            int lineno = 0;
            int first = 0;
            int last = 0;
            in >> lineno >> first >> last;
            in.get();
            std::string filename;
            std::getline(in, filename);
            flpr = new FileLine{filename};
            flpr->lineno(lineno);
            flpr->column(first, last);
        }
        return flpr;
    }
};

//! What is missing as text: for each entity the line, its place, and those of the values
std::string reportMissing() {
    std::string out;
    for (const auto& entry : s_missing) {
        out += entry.first + '\n' + Places::textOf(entry.second.flp) + '\n';
        for (const auto& value : entry.second.values) {
            out += Places::textOf(value.second.flp) + '\n';
        }
    }
    return out;
}

//! Run copies until one misses nothing. Returns in that, or with false after an error.
bool findInCopies(VInFilter* filterp) {
    Places places;
    const int maxCopies = std::max(v3Global.opt.moduleRecursionDepth(), 1);
    for (int copies = 1;; ++copies) {
        s_copyp.reset(new V3VhdlCopy);
        if (s_copyp->isCopy()) {
            V3Stats::addStat("VHDL, Runs up to V3Param to find generics", copies - 1);
            return true;
        }
        std::istringstream in{s_copyp->wait(filterp)};
        std::string line;
        std::string place;
        const Variant* lastp = nullptr;
        while (std::getline(in, line)) {
            std::getline(in, place);
            Variant variant = parseLine(line, places.find(place));
            UASSERT(lineOf(variant) == line,
                    "Copy of the process misses what cannot be read: " << line);
            for (auto& entry : variant.values) {
                std::getline(in, place);
                entry.second.flp = places.find(place);
            }
            lastp = &(s_variants[line] = variant);
        }
        UASSERT(lastp, "Copy of the process misses nothing, but gave up");
        UINFO(1, "Copy " << copies << " of the process misses " << lineOf(*lastp));
        if (copies < maxCopies) continue;
        lastp->flp->v3error("VHDL entity '"
                            << AstNode::prettyName(lastp->entity)
                            << "' and Verilog instantiate each other with new generics at each of "
                            << maxCopies << " levels, which does not seem to end. The last ones: "
                            << lineOf(*lastp));
        return false;
    }
}

#endif

}  // namespace

//######################################################################
// V3VhdlGenerics

std::map<std::string, Variant>& V3VhdlGenerics::variants() { return s_variants; }

void V3VhdlGenerics::addVariant(AstNodeModule* modp) { s_variantps.insert(modp); }

bool V3VhdlGenerics::isVariant(const AstNodeModule* modp) { return s_variantps.count(modp); }

void V3VhdlGenerics::addStandIn(const AstNodeModule* modp, const std::string& entity) {
    s_standInps.emplace(modp, entity);
}

bool V3VhdlGenerics::findVariants(VInFilter* filterp) {
    if (!v3Global.opt.vhdlInstances().empty()) {
        const int errors = V3Error::errorCount();
        readList(v3Global.opt.vhdlInstances());
        return V3Error::errorCount() == errors;
    }
#ifdef _WIN32
    return true;  // choose() tells what to do
#else
    return findInCopies(filterp);
#endif
}

void V3VhdlGenerics::check() {
    V3VhdlLink::beforeParam();
    s_errorsBefore = V3Error::errorCount();  // Those that follow may give wrong values
    if (s_standInps.empty()) return;
    std::map<const AstVar*, std::string> varps;  // To the name of the entity
    for (const auto& entry : s_standInps) {
        entry.first->foreach([&](const AstVar* varp) { varps.emplace(varp, entry.second); });
    }
    v3Global.rootp()->foreach([&](const AstVarXRef* refp) {
        const auto it = varps.find(refp->varp());
        if (it == varps.end()) return;
        if (!V3VhdlLink::isForType(refp)) return;
        refp->v3warn(E_UNSUPPORTED,
                     "Unsupported: type or size of "
                         << refp->prettyNameQ() << " in an instance of VHDL entity '"
                         << AstNode::prettyName(it->second)
                         << "' with generics that Verilog sets. Declare a parameter for the"
                            " size, and use it here and in the instance.");
    });
}

AstNodeModule* V3VhdlGenerics::choose(AstCell* cellp, AstNodeModule* srcModp, VNDeleter& deleter) {
    const auto standInIt = s_standInps.find(srcModp);
    if (standInIt == s_standInps.end()) return srcModp;
    Variant variant;
    variant.entity = standInIt->second;
    variant.flp = cellp->fileline();
    bool ok = true;
    for (AstPin* pinp = cellp->paramsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
        if (!pinp->exprp()) continue;  // `.name()` keeps the default
        const AstConst* const constp = VN_CAST(pinp->exprp(), Const);
        if (!constp) {
            pinp->v3error("VHDL: generic " << pinp->prettyNameQ() << " of entity '"
                                           << AstNode::prettyName(variant.entity)
                                           << "' has a value that is not a constant number,"
                                              " vector or string.");
            ok = false;
            continue;
        }
        variant.values[pinp->modVarp()->name()] = {textOf(constp), pinp->fileline()};
    }
    if (AstPin* const paramsp = cellp->paramsp()) {
        deleter.pushDeletep(paramsp->unlinkFrBackWithNext());
    }
    if (!ok) {
        s_failed = true;
        return nullptr;
    }
    const std::string line = lineOf(variant);
    const auto it = s_variants.find(line);
    if (it != s_variants.end()) {
        it->second.used = true;
        if (!it->second.modp) s_failed = true;  // The frontend has reported why
        return it->second.modp;
    }
    s_failed = true;
    if (!s_missing.emplace(line, variant).second) return nullptr;
#ifndef _WIN32
    if (s_copyp) return nullptr;
#endif
    std::string wayOut = "... Add that line to the file of --vhdl-instances";
#ifndef _WIN32
    wayOut += ", or leave the option out";
#endif
    variant.flp->v3error("VHDL entity '" << AstNode::prettyName(variant.entity)
                                         << "' is not in the list with these generics: " << line
                                         << '\n'
                                         << variant.flp->warnMore() << wayOut);
    return nullptr;
}

void V3VhdlGenerics::finish() {
    if (!s_standInps.empty() && !s_failed) {
        // A stand-in has no logic, so nothing may go on with one
        for (AstNodeModule* const modp : v3Global.rootp()->modulespList()) {
            if (modp->dead() || modp->parameterizedTemplate()) continue;
            modp->foreach([](const AstCell* cellp) {
                UASSERT_OBJ(!s_standInps.count(cellp->modp()), cellp,
                            "Instance of a stand-in for a VHDL entity after V3Param");
            });
        }
    }
    s_standInps.clear();
#ifndef _WIN32
    if (s_copyp) {
        // A later error, as of V3Param, may have given a generic a wrong value. Another copy would
        // only tell what that leads to.
        if (!s_missing.empty() && V3Error::errorCount() == s_errorsBefore) {
            s_copyp->giveUp(reportMissing());
        }
        s_copyp->goOn();
        s_copyp.reset();
    }
#endif
    if (s_failed) V3Error::abortIfErrors();  // Their cells still have a stand-in
    const std::string& output = v3Global.opt.vhdlInstancesOutput();
    if (!output.empty()) writeList(output);
}
