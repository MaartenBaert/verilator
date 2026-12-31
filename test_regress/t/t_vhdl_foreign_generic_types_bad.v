// DESCRIPTION: Verilator: generics of a component of VHDL that differ from the parameters of the Verilog module
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module leaf #(
    parameter W = 8,
    parameter [W-1:0] WIDE = 0,
    parameter [7:0] NARROW = 0,
    parameter ANY = 0,
    parameter integer NUMBER = 0,
    parameter real EXACT = 0,
    parameter string STR = "",
    parameter [23:0] TEXT = "abc",
    parameter [7:0] BYTE = 0
) (
    input a
);
endmodule
