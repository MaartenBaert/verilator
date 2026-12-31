// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// At the start a hierarchical block sees all inputs at once, so its clocks have no edge there and
// its resets work, also if they come from another block

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module divider (
    input clk,
    input rst,
    input [3:0] value,
    output logic half = 0,
    output logic [3:0] q = 9,
    output int edges = 0
);
  /*verilator hier_block*/
  always @(posedge clk or posedge rst) if (rst) half <= 1; else half <= ~half;
  always @(posedge clk or posedge rst) if (rst) q <= value; else q <= 7;
  always @(edge clk) edges <= edges + 1;
endmodule

module t;
  logic a = 0;
  logic one = 1;
  wire clk = ~a;
  wire half[2];
  wire [3:0] q[4];
  int edges[4];
  int n = 0;
  divider u_first (clk, one, 4'd5, half[0], q[0], edges[0]);
  divider u_second (half[0], one, q[0], half[1], q[1], edges[1]);
  divider u_off (clk, 1'b0, 4'd5, , q[2], edges[2]);
  divider u_not (~half[1], ~one, 4'd5, , q[3], edges[3]);
  always @(edge half[1]) n <= n + 1;

  initial begin
    #1;
    `checkd(half[0], 1);
    `checkd(half[1], 1);
    `checkd(q[0], 5);
    `checkd(q[1], 5);
    `checkd(q[2], 9);
    `checkd(q[3], 9);
    foreach (edges[i]) `checkd(edges[i], 0);
    `checkd(n, 0);
    one = 0;
    a = 1;
    #1;
    a = 0;
    #1;
    `checkd(half[0], 0);
    `checkd(q[0], 7);
    `checkd(q[2], 7);
    `checkd(edges[0], 2);
    `checkd(edges[1], 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
