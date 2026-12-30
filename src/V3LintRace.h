// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Lint checks for code that tools simulate differently
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************

#ifndef VERILATOR_V3LINTRACE_H_
#define VERILATOR_V3LINTRACE_H_

#include "config_build.h"
#include "verilatedos.h"

class AstNetlist;
class AstNode;

//============================================================================

class V3LintRace final {
public:
    static void lintAll(AstNetlist* nodep) VL_MT_DISABLED;

    // Whether the block is Verilog, and not for a test bench
    static bool isLogic(const AstNode* nodep) VL_MT_DISABLED;
};

#endif  // Guard
