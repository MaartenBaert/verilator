// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Large constants of VHDL in the generated C++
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

#ifndef VERILATOR_V3VHDLCONST_H_
#define VERILATOR_V3VHDLCONST_H_

#include "config_build.h"
#include "verilatedos.h"

#include <string>

class AstNetlist;

//! An array of VHDL is one vector, so the initial value of a memory is one constant. Often most
//! elements have the same value, and then the C++ need not have every word. Constants of Verilog
//! are written as they always are.
class V3VhdlConst final {
public:
    //! Note a file with VHDL
    static void addFile(const std::string& filename) VL_MT_DISABLED;
    //! Replace the assignments of such a constant by statements that fill the variable with the
    //! element and then set the part that is different
    static void fillAll(AstNetlist* rootp) VL_MT_DISABLED;
};

#endif  // Guard
