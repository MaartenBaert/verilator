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

#ifndef VERILATOR_V3VHDLGENERICS_H_
#define VERILATOR_V3VHDLGENERICS_H_

#include "config_build.h"
#include "verilatedos.h"

#include <map>
#include <string>

class AstCell;
class AstNodeModule;
class FileLine;
class VInFilter;
class VNDeleter;

//! Verilog instances that set generics of a VHDL entity. The VHDL frontend elaborates before
//! V3Param knows the values, so it works from a list of the entities and values that Verilog
//! needs.
//!
//! The list comes from a file, or from copies of this process. A copy runs up to the end of
//! V3Param and reports what it misses there. Then another copy starts, with a longer list. The
//! first one that misses nothing goes on as the real run, and the others leave nothing behind. The
//! original only waits for them.
//!
//! Until V3Param, such an instance is one of a stand-in: a module with the ports and signals of
//! the entity, without their types, and an untyped parameter for each generic.
class V3VhdlGenerics final {
public:
    struct Value final {
        std::string text;  // A constant of Verilog, see textOf
        FileLine* flp = nullptr;  // What sets the generic
    };
    //! An entity with values for some of its generics. The names are those of the AST.
    struct Variant final {
        std::string entity;
        std::map<std::string, Value> values;  // By generic
        FileLine* flp = nullptr;  // An instance, or the line of the list
        AstNodeModule* modp = nullptr;  // The module, once elaborated
        bool used = false;  // V3Param has an instance of it
    };

    //! Before V3Param: report what it would take from a stand-in that only the module has
    static void check() VL_MT_DISABLED;
    //! For V3Param: the module for an instance, which is srcModp if that is no stand-in. Null
    //! after an error. The deleter is for nodes that V3Param may still have a pointer to.
    static AstNodeModule* choose(AstCell* cellp, AstNodeModule* srcModp,
                                 VNDeleter& deleter) VL_MT_DISABLED;
    //! V3Param is done, so all values are known. A copy that misses something ends here.
    static void finish() VL_MT_DISABLED;

    //! For the frontend: get the list, which may return in a copy of the process. There must be no
    //! error so far. False after one.
    static bool findVariants(VInFilter* filterp) VL_MT_DISABLED;
    static std::map<std::string, Variant>& variants() VL_MT_DISABLED;
    static void addVariant(AstNodeModule* modp) VL_MT_DISABLED;
    //! Whether V3Param may give it to an instance, which until then nothing shows
    static bool isVariant(const AstNodeModule* modp) VL_MT_DISABLED;
    static void addStandIn(const AstNodeModule* modp, const std::string& entity) VL_MT_DISABLED;
};

#endif  // Guard
