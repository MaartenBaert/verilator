// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Lists that need no message, as the block runs at the start, or is no logic

module t (
    input clk,
    input [3:0] in,
    output reg [3:0] q0,
    output reg [3:0] q1,
    output reg [3:0] q2,
    output reg [3:0] q3,
    output reg [3:0] q4,
    output reg [3:0] q5,
    output reg [3:0] q6
);

  // Combinational, runs at the start
  reg s = 0;
  always @(s) q0 = {3'd2, !s};
  always_comb q1 = {3'd2, !s};

  // A signal without a value at the start
  reg r;
  always @(posedge clk) r <= in[0];
  always @(s or r) q2 <= {2'd2, s, r};
  always @(in) q3 <= in;
  wire k = 1'b1;
  always @(k) q4 <= {3'd2, k};

  // Counts events
  reg [3:0] count = 0;
  always @(s) count <= count + 1;
  always @(posedge clk) q5 <= count;

  // Has an edge
  always @(posedge clk or s) q6 <= in;

  // Only prints it, or nothing reads the result
  reg [3:0] unread;
  always @(s) $display("%b", s);
  always @(s) unread <= {3'd2, s};

  // Test benches
  reg [3:0] seen, later;
  always @(s) later <= #1 {3'd2, s};
  always @(s) begin
    seen <= {3'd2, s};
    if (seen == 3) $finish;
  end
  always @(posedge clk) if (later == 4) $stop;

  // The clocking event of an assertion is no list
  assert property (@(s) $past(in) == 0 ##1 in == 1);
  cover property (@(s) in == 2);

  // Told so
  reg [3:0] off;
  // verilator lint_off SENSINIT
  always @(s) off <= {3'd2, s};
  // verilator lint_on SENSINIT
  always @(posedge clk) $display("%d", off);

  initial #10 s = 1;
endmodule
