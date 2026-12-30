// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Lists whose signals all have a value from the start, in logic

module sub (
    input s,
    output reg [3:0] a
);
  always @(s) a <= {3'd2, !s};  // Reported once for both instances
endmodule

module t (
    output [3:0] q0,
    output [3:0] q1,
    output reg [3:0] q2,
    output reg [3:0] q3,
    output reg q4,
    output reg [3:0] q5
);

  reg [3:0] r;
  reg s = 0;
  always @(s) r <= {3'd3, s};
  always @* q3 = r + 1;  // Something else reads the result

  bit two;
  wire copy = s;

  sub sub0 (.s, .a(q0));
  sub sub1 (.s(two), .a(q1));

  // Also with '=', if it does something else that is no logic
  always @(copy or two) begin
    q2 = {2'd1, copy, two};
    $display("%b", q2);
  end

  // A copy of a clock
  reg clk = 1;
  always #5 clk = !clk;
  always @(clk) q4 <= clk;

  // Never changes
  reg [3:0] width = 9;
  wire [3:0] w = width;
  always @(w) q5 <= w;
endmodule
