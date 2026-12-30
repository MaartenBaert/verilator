// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: First value of a signal as a change of it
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

#ifndef VERILATOR_V3FIRSTCHANGE_H_
#define VERILATOR_V3FIRSTCHANGE_H_

#include "config_build.h"
#include "verilatedos.h"

class AstNetlist;
class AstNodeExpr;
class AstSenItem;
class FileLine;

//============================================================================

class V3FirstChange final {
public:
    static void firstChangeAll(AstNetlist* nodep) VL_MT_DISABLED;
    static void resetStartAll(AstNetlist* nodep) VL_MT_DISABLED;
    static void resetLogicAll(AstNetlist* nodep, bool readsOnly) VL_MT_DISABLED;
    // The item of a list that says that the block has a reset, which is active if 'condp' is true
    static AstSenItem* newResetMark(FileLine* flp, AstNodeExpr* condp) VL_MT_DISABLED;
};

#endif  // Guard
