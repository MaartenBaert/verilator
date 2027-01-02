// DESCRIPTION: Verilator: VHDL messages of combinational logic in hierarchical blocks
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2027 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module block_d (
    input [7:0] x,
    input [7:0] y,
    output [7:0] q,
    output [7:0] r
);
  /*verilator hier_block*/
  unit #(.N(0)) u0 (.x, .y, .q);
  unit #(.N(1)) u1 (.x, .y, .q(r));
endmodule

module top;
  logic [7:0] x = 0;
  logic [7:0] y = 0;
  wire [7:0] q0, q1, r0, r1;
  block_d b0 (.x(x), .y(y), .q(q0), .r(r0));
  block_d b1 (.x(x + 8'd16), .y(y), .q(q1), .r(r1));
  initial begin
    for (int i = 0; i < 40; i += 5) begin
      #1 x = 8'(i);
      #1 y = y + 1;  // Makes nothing new
    end
    #1;
    if (q0 !== (x ^ y)) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
