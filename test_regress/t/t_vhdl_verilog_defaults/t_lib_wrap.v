// DESCRIPTION: Verilator: VHDL entity with its defaults in Verilog and other values in VHDL
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t_lib_wrap (
    output [7:0] q
);
  wire [7:0] x, y;
  // Nothing else needs these
  late u_late (.q(x));
  only_here u_here (.q(y));
  assign q = x + y;
endmodule
