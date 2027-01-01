// DESCRIPTION: Verilator: ports of a component of VHDL that differ from those of the Verilog module
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module leaf #(
    parameter W = 8
) (
    input [W-1:0] d,
    input [W/2-1:0] half,
    output q,
    inout io,
    output integer i,
    output real r,
    output u[1:0],
    input [7:0] byte_in,
    input real level,
    output [63:0] amount,
    input [1:0] flag,
    output extra
);
endmodule
