// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: The parts of records and arrays of VHDL
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2027-2027 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************

#ifndef VERILATOR_V3VHDLSHAPE_H_
#define VERILATOR_V3VHDLSHAPE_H_

#include "config_build.h"
#include "verilatedos.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

class AstNetlist;

//! What a record or an array of VHDL consists of. The variable is a vector, and every select one
//! of bits. Only V3Decompose sees the parts, so that it can make a variable of each: other passes
//! treat a struct in ways of their own. AstVar::vhdlShapep gives the shape until then, and keeps
//! V3Const from merging selects of several parts.
class V3VhdlShape final {
public:
    int width = 0;  // Number of bits
    int left = 0;  // Index range of an array
    int right = 0;
    std::unique_ptr<V3VhdlShape> elemp;  // Element of an array
    // The fields of a record that have any bits, the most significant one first
    std::vector<std::pair<std::string, std::unique_ptr<V3VhdlShape>>> fields;

    bool hasParts() const { return elemp || !fields.empty(); }

    //! Keep a shape that variables are to have
    static const V3VhdlShape* keep(std::unique_ptr<V3VhdlShape> shapep) VL_MT_DISABLED;
    //! Just before V3Decompose: give each variable with a shape a type with these parts
    static void applyAll(AstNetlist* rootp) VL_MT_DISABLED;
};

#endif  // Guard
