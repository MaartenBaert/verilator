// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Blocking assignments in blocks with a clock that need no message

module t (
    input clk,
    input clk2,
    input rst,
    input [7:0] a,
    output reg [7:0] q0,
    output reg [7:0] q1,
    output reg [7:0] q2,
    output reg [7:0] q3,
    output [7:0] q4,
    output reg [7:0] q5,
    output reg [7:0] q6,
    output [7:0] q7,
    output reg [7:0] q8
);

  // Only this block reads it
  reg [7:0] tmp;
  always @(posedge clk) begin
    tmp = a + 1;
    q0 <= tmp ^ 1;
  end

  // Every block assigns it before it reads it
  integer i;
  always @(posedge clk) for (i = 0; i < 8; i = i + 1) q1[i] <= a[7-i];
  always @(posedge clk) for (i = 0; i < 8; i = i + 1) q2[i] <= a[i] ^ a[7-i];

  // Another clock, or the other edge
  reg [7:0] r3;
  reg [7:0] r3n;
  always @(posedge clk) r3 = a;
  always @(posedge clk2 or posedge rst)
    if (rst) q3 <= 0;
    else q3 <= r3 ^ r3n;
  always @(negedge clk) r3n = r3;

  // Leaves the module through logic
  reg [7:0] r4;
  always @(posedge clk) r4 = a;
  assign q4 = ~r4;

  // Other bits, that '<=' writes
  reg [7:0] r5;
  always @(posedge clk) begin
    r5[3:0] = a[3:0];
    r5[7:4] <= a[7:4] ^ r5[3:0];
  end
  always @(posedge clk) q5 <= {4'd0, r5[7:4]};

  // Bits that do not exist
  // verilator lint_off SELRANGE
  reg [7:0] r10;
  always @(posedge clk) r10[9] = a[0];
  // verilator lint_on SELRANGE

  // A clock
  reg div = 0;
  reg [7:0] slow;
  always @(posedge clk) div = ~div;
  always @(posedge div) slow <= a;

  // Only printed
  reg [7:0] r6;
  reg [7:0] r7;
  always @(posedge clk) r6 = a;
  always @(posedge clk) begin
    r7 <= a;
    $display("%d", r6);
  end

  // Told so
  // verilator lint_off BLKSEQRACE
  reg [7:0] r8;
  // verilator lint_on BLKSEQRACE
  reg [7:0] r9;
  always @(posedge clk) r8 = a;
  always @(posedge clk) r9 <= r8;

  // Results of a block without a clock that do not depend on it
  reg [7:0] r11;
  reg [7:0] w11, w12;
  reg [1:0] w13;
  always @(posedge clk) r11 = a;
  always @* begin
    w11 = r11;
    w12 = ~a;
    w13[0] = r11[0];
    w13[1] = a[1];
  end
  always @(posedge clk) q6 <= {w12[7:1], w13[1]};
  assign q7 = w11;

  // Different bits of a vector as the clocks
  wire [1:0] clks = {clk2, clk};
  reg [7:0] r13, r13b;
  always @(posedge clks[0]) r13 = a;
  always @(posedge clks[1]) r13b <= r13;

  // Written later than the edge
  reg [7:0] r14;
  always @(posedge clk) #1 r14 = a;
  always @(posedge clk) q8 <= r14;
endmodule
