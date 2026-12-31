// DESCRIPTION: Verilator: generics of VHDL entities in hierarchical blocks
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module block #(
    parameter N = 4
) (
    input clk,
    output [N-1:0] q
);
  /*verilator hier_block*/
  counter #(
      .WIDTH(N),
      .step(N - 2)
  ) u (
      .clk(clk),
      .q(q)
  );
endmodule

module t;
  reg clk = 0;
  wire [7:0] a;
  wire [4:0] b;
  wire [5:0] c;
  block #(8) u8 (
      clk,
      a
  );
  block #(5) u5 (
      clk,
      b
  );
  counter #(6) u6 (
      clk,
      c
  );
  initial begin
    repeat (10) begin
      #1 clk = 1;
      #1 clk = 0;
    end
    if (a !== 8'd60 || b !== 5'd30 || c !== 6'd10) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
