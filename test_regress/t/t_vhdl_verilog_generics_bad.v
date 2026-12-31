// DESCRIPTION: Verilator: generics that Verilog cannot set
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  wire [3:0] q;
  sub #(.n(0)) range (q);
  sub #(.n(4.5)) real_for_integer (q);
  sub #(.n(4'b1x00)) unknown (q);
  sub #(.n(4), .b(2)) boolean_2 (q);
  sub #(.n(4), .v(5'd1)) length (q);
  sub #(.n(4), .v(16)) too_large (q);
  sub #(.n(4), .s(8'h61)) no_string (q);
  sub #(.n(4), .r("a")) no_real (q);
  sub #(.b(1)) no_value (q);
  sub #(.N(4)) fine (q);
endmodule
