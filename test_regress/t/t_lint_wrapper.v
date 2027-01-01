// DESCRIPTION: Verilator: no warnings about the wrappers of hierarchical blocks and libraries
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// The user cannot change the wrapper, so nothing may be reported in it, whatever its ports are and
// whatever drives them. Clocks with a value from their declaration had SENSINIT there.

`ifndef WRAPPERS
// Sequential
module seq (
    input logic clk,
    input logic [7:0] a,
    output logic [7:0] q = 0
);
  /*verilator hier_block*/
  always @(posedge clk) q <= q + a;
endmodule

module seq_default (
    input logic clk,
    input logic rst = 1'b0,
    input logic en = 1'b1,
    input logic [7:0] a = 8'd3,
    output logic [7:0] q = 0
);
  /*verilator hier_block*/
  always @(posedge clk or posedge rst) if (rst) q <= 9; else if (en) q <= q + a;
endmodule

// Two clocks, and outputs with and without a register
module both (
    input bit clk,
    input logic clk2,
    input logic [7:0] a = 8'd1,
    output logic [7:0] q = 0,
    output logic [7:0] q2 = 0,
    output logic [7:0] y
);
  /*verilator hier_block*/
  always @(edge clk) q <= q + a;
  always @(negedge clk2) q2 <= q2 + a;
  assign y = q ^ a;
endmodule

// Combinational
module comb (
    input logic [7:0] a,
    input logic [7:0] b,
    output logic [7:0] y
);
  /*verilator hier_block*/
  always_comb y = a + b;
endmodule

module comb_default (
    input logic [7:0] a = 8'd40,
    input logic [7:0] b = 8'd2,
    output logic [7:0] y
);
  /*verilator hier_block*/
  assign y = a + b;
endmodule
`endif

module t;
  // Clocks that have a value from the start, in several ways, and one that has not
  logic clk = 0;
  logic high = 1;
  bit two;
  logic late;
  logic divided = 0;
  wire gated = clk & high;
  logic rst = 1;
  logic [7:0] one = 1;
  always @(posedge clk) divided <= ~divided;

  wire [7:0] s[5], d[4], b[3], b2[3], by[3], c[4];
  seq u_s0 (.clk(clk), .a(one), .q(s[0]));
  seq u_s1 (.clk(high), .a(one), .q(s[1]));
  seq u_s2 (.clk(two), .a(8'd1), .q(s[2]));
  seq u_s3 (.clk(late), .a(one), .q(s[3]));
  seq u_s4 (.clk(gated), .a(s[0]), .q(s[4]));
  seq_default u_d0 (.clk(clk), .q(d[0]));
  seq_default u_d1 (.clk(clk), .rst(rst), .en(high), .a(one), .q(d[1]));
  seq_default u_d2 (.clk(divided), .rst(), .a(), .q(d[2]));
  seq_default u_d3 (.clk(1'b1), .rst(1'b1), .q(d[3]));
  both u_b0 (.clk(clk), .clk2(high), .q(b[0]), .q2(b2[0]), .y(by[0]));
  both u_b1 (.clk(two), .clk2(clk), .a(one), .q(b[1]), .q2(b2[1]), .y(by[1]));
  both u_b2 (.clk(divided), .clk2(late), .a(8'd2), .q(b[2]), .q2(b2[2]), .y(by[2]));
  comb u_c0 (.a(one), .b(s[0]), .y(c[0]));
  comb u_c1 (.a(8'd1), .b(8'd2), .y(c[1]));
  comb_default u_c2 (.y(c[2]));
  comb_default u_c3 (.a(one), .b(), .y(c[3]));

  // verilog_format: off
`define check(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d (%s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`"); $stop; end while(0);
  // verilog_format: on

  initial begin
    late = 0;
    #1;
    foreach (s[i]) `check(s[i], 0);
    `check(d[0], 0);
    `check(d[1], 9);
    `check(d[2], 0);
    `check(d[3], 9);
    foreach (b[i]) `check(b[i], 0);
    foreach (b2[i]) `check(b2[i], 0);
    `check(by[0], 1);
    `check(by[1], 1);
    `check(by[2], 2);
    `check(c[0], 1);
    `check(c[1], 3);
    `check(c[2], 42);
    `check(c[3], 3);
    rst = 0;
    repeat (4) begin
      #1 clk = 1;
      two = 1;
      late = 1;
      #1 clk = 0;
      two = 0;
      late = 0;
    end
    #1 high = 0;
    #1;
    `check(s[0], 4);
    `check(s[1], 0);
    `check(s[2], 4);
    `check(s[3], 4);
    `check(s[4], 6);
    `check(d[0], 12);
    `check(d[1], 13);
    `check(d[2], 6);
    `check(d[3], 9);
    `check(b[0], 8);
    `check(b2[0], 1);
    `check(by[0], 9);
    `check(b[1], 8);
    `check(b2[1], 4);
    `check(by[1], 9);
    `check(b[2], 8);
    `check(b2[2], 8);
    `check(by[2], 10);
    `check(c[0], 5);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
