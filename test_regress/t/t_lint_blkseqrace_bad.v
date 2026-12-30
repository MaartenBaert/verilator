// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Blocking assignments that another block on the same clock reads

module stage (
    input clk,
    input [7:0] in,
    output reg [7:0] out
);
  always @(posedge clk) out = in;  // Reported once for all instances
endmodule

module t (
    input clk,
    input rst_n,
    input [2:0] addr,
    input [7:0] a,
    output reg [7:0] q0,
    output reg [7:0] q1,
    output reg [7:0] q2,
    output reg [7:0] q3,
    output [7:0] q4,
    output reg [7:0] q5,
    output reg [7:0] q6,
    output reg [7:0] q7
);

  reg [7:0] r0;
  always @(posedge clk) r0 = a;
  always @(posedge clk) q0 <= r0;

  // Through logic without a clock, and with an asynchronous reset
  reg [7:0] r1;
  reg [7:0] w1 = 0;
  wire [7:0] w2 = r1 + 1;
  always @(posedge clk or negedge rst_n)
    if (!rst_n) r1 = 0;
    else r1 = a;
  always @(w2) w1 = w2 ^ 1;
  always @(posedge clk) q1 <= w1;

  // Two registers that exchange their values
  reg [7:0] x, y;
  always @(posedge clk) x = rst_n ? y : a;
  always @(posedge clk) y = rst_n ? x : ~a;
  always @* q2 = x ^ y;

  // A memory
  reg [7:0] mem[8];
  always @(posedge clk) mem[addr] = a;
  always @(posedge clk) q3 <= mem[addr];

  // Through ports
  wire [7:0] s;
  stage stage0 (.clk, .in(a), .out(s));
  stage stage1 (.clk, .in(s), .out(q4));

  // Only some bits
  reg [7:0] r5;
  always @(posedge clk) begin
    r5[3:0] = a[3:0];
    r5[7:4] <= a[7:4];
  end
  always @(posedge clk) q5 <= {4'd0, r5[3:0]};

  // At the write of the bits that are read, even if others are written before
  reg [7:0] r6;
  always @(posedge clk) begin
    r6[7:4] = a[7:4];
    r6[2:0] = a[2:0];
  end
  always @(posedge clk) q6 <= {5'd0, r6[2:0]};

  // The pass does not look at conditions
  reg [7:0] r7;
  always @(posedge clk) if (rst_n) r7 = a;
  always @(posedge clk) if (!rst_n) q7 <= r7;

  // A bit of a vector as the clock
  wire [1:0] clks = {~clk, clk};
  reg [7:0] r8, q8;
  always @(posedge clks[1]) r8 = a;
  always @(posedge clks[1]) q8 <= r8;
endmodule
