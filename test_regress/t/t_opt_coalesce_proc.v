// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// A copy read by the procedure that writes its source with a blocking
// assignment still has the value from before.

// verilog_format: off
module t;
  logic a, b, e;
  wire want = b ? e : a;
  // 1. the reported form
  logic x1, n1, q1; assign x1 = n1; always_comb begin n1 = a; q1 = x1; if (b) n1 = e; end
  // 2. the copy is made by an always_comb instead of an assign
  logic x2, n2, q2; always_comb x2 = n2; always_comb begin n2 = a; q2 = x2; if (b) n2 = e; end
  // 3. through a chain of two copies
  logic x3, y3, n3, q3; assign y3 = n3; assign x3 = y3; always_comb begin n3 = a; q3 = x3; if (b) n3 = e; end
  // 4. through a port
  logic x4, n4, q4; buffer u4(.i(n4), .o(x4)); always_comb begin n4 = a; q4 = x4; if (b) n4 = e; end
  // 5. a vector
  logic [3:0] x5, n5, q5; assign x5 = n5; always_comb begin n5 = {4{a}}; q5 = x5; if (b) n5 = {4{e}}; end
  // 6. a task writes the source
  logic x6, n6, q6; assign x6 = n6; task w6(input logic v); n6 = v; endtask always_comb begin w6(a); q6 = x6; if (b) w6(e); end
  // 7. a function reads the copy
  logic x7, n7, q7; assign x7 = n7; function logic r7(); return x7; endfunction always_comb begin n7 = a; q7 = r7(); if (b) n7 = e; end
  // control: the block does not read the copy
  logic x9, n9, q9; assign x9 = n9; assign q9 = x9; always_comb begin n9 = a; if (b) n9 = e; end
  int bad = 0;
  task automatic check(string name, logic got, logic exp);
    if (got !== exp) begin bad++; $write("%%Error:  %s: a=%b b=%b e=%b got %b expected %b\n", name, a, b, e, got, exp); end
  endtask
  initial begin
    for (int i = 0; i < 16; i++) begin
      {a, b, e} = 3'(i * 5); #1;
      check("1 assign", q1, want); check("2 always_comb", q2, want); check("3 chain", q3, want); check("4 port", q4, want);
      check("5 vector", &q5, want); check("9 control", q9, want);
      check("6 task", q6, want); check("7 function", q7, want);
    end
    if (bad != 0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
module buffer(input logic i, output logic o); assign o = i; endmodule
