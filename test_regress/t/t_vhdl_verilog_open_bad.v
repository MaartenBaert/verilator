// DESCRIPTION: Verilator: inputs of VHDL entities that Verilog cannot leave open
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  wire a, b, c, d;
  opened #(.w(4)) length (.ce(1'b1), .user(), .q(a));
  opened #(.top(9)) range (.ce(1'b1), .user(), .q(b));
  opened #(.w(4), .top(9)) fine (.ce(1'b1), .d(4'd1), .i(2), .user(), .q(c));
  opened #(.w(8)) no_elements (.ce(1'b1), .user(1'b0), .q(d));
endmodule
