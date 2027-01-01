// DESCRIPTION: Verilator: run-time checks of VHDL in Verilog
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module block(input clk, input [3:0] i, input signed [7:0] s, output [1:0] q, output [1:0] c, output signed [3:0] r);
  /*verilator hier_block*/
  mid m (.clk(clk), .i(i), .s(s), .q(q), .c(c), .r(r));
endmodule
module t;
  reg clk = 0; reg [3:0] i = 0; reg signed [7:0] s = 0; wire [1:0] q, c, q2, c2; wire signed [3:0] r, r2;
  block b1 (.clk(clk), .i(i), .s(s), .q(q), .c(c), .r(r));
  block b2 (.clk(clk), .i(4'd15), .s(8'sd1), .q(q2), .c(c2), .r(r2));
  integer n;
  initial begin
    for (n = 0; n < 12; n = n + 1) begin i <= n; s <= n; #1 clk = 1; #1 clk = 0; end
    $finish;
  end
endmodule
