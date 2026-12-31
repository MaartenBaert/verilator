// DESCRIPTION: Verilator: binds to an entity of which Verilog sets the generics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

logic [7:0] Dunit = 8'h30;
parameter [7:0] PLUS = 8'h0c;

module check (
    input [7:0] value,
    input [7:0] sum
);
  parameter [7:0] EXPECTED = 0;
  initial begin
    #1;
    if (value !== EXPECTED || sum !== EXPECTED + 8'h3c) begin
      $write("%%Error: %m: %x %x\n", value, sum);
      $stop;
    end
  end
endmodule

module t;
  // verilator lint_off VHDLCASE
  // verilator lint_off DEFPARAM
  wire [7:0] a, b, c, d;
  // Names that look the same in the messages of Verilator
  \TOP.sub #(.\TOP.width (3), .width(4)) u1 (.value(a));
  \TOP.sub #(.width(7)) u2 (.value(b));
  \TOP.sub u3 (.value(c));
  \TOP.sub u4 (.value(d));
  defparam u4.\TOP.width = 8;
  inner_top h ();
  // Each of them has what the bind names, and another module after V3Param. $unit has the rest.
  bind \TOP.sub check #(.EXPECTED(8'h22)) k (
      .value(INNER),
      .sum(inner + Dunit + PLUS)
  );
  // The port that .* connects has another case, and what is bound gets a generic too
  bind \TOP.sub observer #(.twice(1)) o (.*);
  initial begin
    #2;
    if (a !== 34 || b !== 27 || c !== 21 || d !== 81) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
