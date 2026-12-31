// DESCRIPTION: Verilator: what an instance with generics of VHDL does not support
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  wire q;
  wire [7:0] r;
  sub #(.n(8)) u_sub (.q(r));
`ifdef SIZE
  localparam SIZE = $bits(u_sub.q);
`else
  colored #(.c(1)) u_colored (.q(q));
`endif
endmodule
