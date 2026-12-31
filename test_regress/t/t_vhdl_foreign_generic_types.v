// DESCRIPTION: Verilator: generics of a component of VHDL of other types than integer
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module show #(
    parameter W = 4,
    parameter PLAIN = 1'b0,  // Takes the type of the value
    parameter [W-1:0] RANGED = 0,
    parameter signed [7:0] WITH_SIGN = 0,
    parameter bit [0:0] FLAG = 0,
    parameter TEXT = "none",
    parameter [8*5:1] PADDED = "FALSE",
    parameter string STR = "",
    parameter RATIO = 1.0,
    parameter real EXACT = 0
) (
    output [W-1:0] ranged_o,
    output [$bits(PLAIN)-1:0] plain_o,
    output negative_o,
    output signed [15:0] sum_o,
    output [4:0] is_o
);
  assign ranged_o = RANGED;
  assign plain_o = PLAIN;
  assign negative_o = PLAIN < 0;
  assign sum_o = 16'(WITH_SIGN) / 16'sd2 + 16'($rtoi(RATIO * 4.0)) + 16'($rtoi(EXACT));
  assign is_o[0] = FLAG;
  // verilator lint_off WIDTHEXPAND
  assign is_o[1] = TEXT == "yes";  // As with a parameter that Verilog sets
  // verilator lint_on WIDTHEXPAND
  assign is_o[2] = PADDED == "TRUE";
  assign is_o[4] = TEXT == "";
  generate
    if (STR == "deep") assign is_o[3] = 1'b1;
    else assign is_o[3] = 1'b0;
  endgenerate
endmodule
