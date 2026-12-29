// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Lists without an edge that need no message

module t (
    input clk,
    input en,
    input [2:0] addr,
    input [7:0] a,
    input [7:0] b,
    output reg [7:0] q0,
    output reg [7:0] q1,
    output reg [7:0] q2,
    output reg [7:0] q3,
    output reg [7:0] q4,
    output reg [7:0] q5,
    output reg [7:0] q6,
    output reg [7:0] q7
);

  parameter MASK = 8'h5a;

  // Complete lists, also in another way
  always @(a or b) q0 = a & b & MASK;
  always @(a[3:0], a[7:4]) q1 = a;

  // Assigned before it is read, and a loop variable
  reg [7:0] tmp;
  integer i;
  always @(a, b) begin
    tmp = a;
    for (i = 0; i < 8; i = i + 1) q2[i] = tmp[i] ^ b[7-i];
  end

  // A table
  reg [7:0] rom[8];
  initial begin
    for (int n = 0; n < 8; ++n) rom[n] = 8'(n * 3);
  end
  always @(addr) q3 = rom[addr];

  // A latch
  always @(en or a) if (en) q4 = a;

  // Counts events
  reg [7:0] count = 0;
  always @(a) count = count + 1;
  reg [7:0] count2 = 0;
  always @(a) count2 <= count2 + 1;
  always @(posedge clk) q5 <= count ^ count2;

  // Only prints it
  always @(a) begin
    q6 = a;
    $display("%d %d", a, b);
  end
  always @(a) $display("%d", b);

  // The constant condition leaves out the read
  generate
    always @(a) begin
      q7 = a;
      if (MASK == 0) q7 = b;
    end
  endgenerate

  // Test benches
  reg clk2;
  always @(clk) #1 clk2 = en;
  event ev;
  reg [7:0] seen;
  always @(ev) seen = a;
  always @(a) if (a == b) $stop;

  // Told so
  reg [7:0] off;
  // verilator lint_off SENSMISSING
  always @(a) off = b;
  // verilator lint_on SENSMISSING
endmodule
