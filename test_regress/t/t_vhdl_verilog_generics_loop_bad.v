// DESCRIPTION: Verilator: VHDL and Verilog instantiate each other without an end
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module up #(parameter n = 0) (output q);
  down #(.n(n)) u (.q(q));
endmodule

module t;
  wire q;
  up u (.q(q));
endmodule
