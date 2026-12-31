// DESCRIPTION: Verilator: messages while the generics that Verilog sets are found
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module middle #(
    parameter n = 0
) (
    output [3:0] q
);
  wire [1:0] narrow = q;  // A warning
  inner #(.n(n)) u (.q(q));
endmodule

module t;
  wire [3:0] q;
  wire [3:0] r;
  outer #(.n(1)) u (.q(q));
  initial $display("%b", q);
`ifdef EARLY
  inner #(.n(nothing)) v (.q(r));
`endif
`ifdef LATE
  inner #(.n(4)) v (.q(r));
  assign r = missing.q;
`endif
endmodule
