// DESCRIPTION: Verilator: VHDL entity with its defaults in Verilog and other values in VHDL
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  wire [7:0] a, b, c;
  value direct (.q(a));
  t_wrap wrap (.q(b));
  t_lib_wrap lib (.q(c));
  initial begin
    #1;
    if (a !== 8'd5 || b !== 8'd12 || c !== 8'd13) $stop;
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
