// DESCRIPTION: Verilator: generics of a component of VHDL as parameters of a Verilog module
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module scaler #(
    parameter Width = 4,
    parameter integer OFFSET = -1,
    parameter [0:0] INVERT = 0,
    parameter UNUSED_HERE = 7,
    localparam TOP = Width - 1
) (
    input [TOP:0] d,
    input [Width-1:0] e,
    output [2*Width-1:0] q
);
  wire [Width-1:0] sum = d + e + OFFSET[Width-1:0];
  assign q = {{Width{UNUSED_HERE == 7}}, INVERT ? ~sum : sum};
endmodule
