// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Lists that lack a signal which the block reads

module sub (
    input [7:0] in,
    input [7:0] other,
    output reg [7:0] out
);
  always @(in) out = in ^ other;  // Reported once for both instances
endmodule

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
    output [7:0] q7,
    output [7:0] q8,
    output reg [7:0] q9
);

  always @(a) q0 = a & b;

  // Also with '<=', and where the list has only some bits
  always @(a[3:0]) q1 <= a;

  // Combinational in hardware, not registers
  always @(clk) q2 <= a;
  always @(clk) if (clk) q3 = b;

  // A memory
  reg [7:0] mem[8];
  always @(posedge clk) if (en) mem[addr] <= a;
  always @(addr) q4 = mem[addr];

  // Through a function
  function [7:0] masked(input [7:0] value);
    masked = value & b;
  endfunction
  always @(a) q5 = masked(a);

  // Something else is also printed
  always @(a) begin
    q6 = a | b;
    $display("%d", b);
  end

  sub sub0 (.in(a), .other(b), .out(q7));
  sub sub1 (.in(b), .other(a), .out(q8));

  // Reads the old value of what it writes with '<='
  reg [7:0] r9;
  always @(a) begin
    r9 <= a;
    q9 = ~r9;
  end
endmodule
