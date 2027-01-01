// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Default values of input ports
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

#ifndef VERILATOR_V3PORTDEFAULT_H_
#define VERILATOR_V3PORTDEFAULT_H_

#include "config_build.h"
#include "verilatedos.h"

class AstNetlist;
class AstNode;
class AstVar;

//! The default of an input is the value of the pin of each instance that leaves the input open,
//! and has no effect on the others (IEEE 1800-2023 23.2.2.4). V3LinkParse makes an assignment at
//! the start of it, as the expression is one of the module. That is right unless an instance
//! connects the input. Then this pass, after V3Width, moves the value to the pins that are open,
//! where static initializers may not see it yet, like any constant that is written in a pin.
class V3PortDefault final {
public:
    static void connectAll(AstNetlist* rootp) VL_MT_DISABLED;
    //! For V3ProtectLib: the declaration of an input of the wrapper, with its default if it has
    //! one
    static AstNode* withDefault(AstVar* portp) VL_MT_DISABLED;
};

#endif  // Guard
