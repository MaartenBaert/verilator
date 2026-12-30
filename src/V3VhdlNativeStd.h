// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend: table of the standard packages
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
// V3VhdlNativeStdTable.h holds the declarations of the packages of libraries STD and IEEE, one
// entry for each name, sorted. An entry has its declarations with `|` between them:
//
//   T enum LITERAL...     T integer    T real    T physical UNIT...
//   T array INDEX ELEMENT      T record FIELD:TYPE...      T access TYPE     T file TYPE
//   S TYPE                a subtype or an alias of a type
//   L TYPE, U TYPE        a literal or a unit of the type
//   C TYPE, O TYPE        a constant, a file object
//   F OTHER RESULT BOUNDS FORMAL...      a function
//   P OTHER - - FORMAL...                a procedure
//
// TYPE is a name of the same package or of STANDARD, or `package.name`. OTHER is the function this
// one is an alias of, or `-`. FORMAL is `[flags]name:TYPE[=default]`, with the flags `?` a
// default,
// `>` out, `*` inout, `$` signal and `#` file. The operations that a type has implicitly are not
// listed: they follow from the type.
//
// BOUNDS gives the index range of a result that is an array, from those of the operands that are
// arrays and the values of those that are integers, each kind numbered from 1:
//
//   LEFT>RIGHT, LEFT<RIGHT       `downto` and `to`, with sums of
//                                n1 length, h1 highest and l1 lowest index, s1 value of an
//                                integer, max(a,b), min(a,b), n1/3 rounded up, numbers, and n
//                                the length of the result
//   =1                           the range of that operand
//   RULE~CONDITION~RULE...       the last one whose condition holds, such as n1=1 or h1<0. A null
//                                operand often gives 0>1, the null array of the package.
//   ?                            depends on the values, or could not be measured
//
// For a result that is a scalar it is `-`, or CONDITION~VALUE, the value for a null operand.
//
//*************************************************************************

#ifndef VERILATOR_V3VHDLNATIVESTD_H_
#define VERILATOR_V3VHDLNATIVESTD_H_

#include "config_build.h"
#include "verilatedos.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace vhdlnative {

struct StdEntry final {
    const char* name;  // Folded
    const char* decls;
};

struct StdPackageTable final {
    const char* library;
    const char* name;
    const StdEntry* entries;  // Sorted by name
    std::size_t count;
    const char* types;  // Names of the types it declares, without subtypes

    //! The declarations of a name, or null
    const char* find(const std::string& entry) const;
    static const StdPackageTable* findPackage(const std::string& package);
};

//! The units of `time`, whose step unit is the femtosecond, so 2 sec is 2e15 and needs 64 bits
struct TimeUnit final {
    const char* name;
    int64_t factor;  // In femtoseconds
};
static constexpr TimeUnit TIME_UNITS[] = {{"fs", 1},
                                          {"ps", 1000},
                                          {"ns", 1000000},
                                          {"us", 1000000000},
                                          {"ms", 1000000000000},
                                          {"sec", 1000000000000000},
                                          {"min", 60000000000000000},
                                          {"hr", 3600000000000000000}};

}  // namespace vhdlnative

#endif  // Guard
