// DESCRIPTION: Verilator: names that only other scopes and architectures have
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Each architecture that is there has one name that fits
module Observe (
    input HIDDEN,
    input Q
);
  always @(HIDDEN or Q) begin
    #1 if (HIDDEN !== Q) $stop;
  end
endmodule

module State (
    input STATE,
    input d
);
  always @(STATE or d) begin
    #1 if (STATE !== d) $stop;
  end
endmodule

module Target (
    input D,
    input b
);
  wire Sum = D & b;
  if (1) begin : inner
    wire d = 1'b0;
  end
endmodule

module t;
  reg d = 1'b0;
  wire [3:0] r;
  wire [2:0] s;

  if (1) begin : active
    wire q;
    if (1) begin : deeper
      leaf u (.*);
    end
    if (1) begin : sibling
      wire D = 1'b0, Q = 1'b0;
    end
    assign s[0] = q;
  end
  if (1) begin : unrelated
    wire D = 1'b0, Q = 1'b0;
  end
  for (genvar i = 1; i < 3; ++i) begin : many
    wire Q;
    value u (.*);
    assign s[i] = Q;
  end
  task work;
    reg D;
    D = 1'b1;
  endtask

  both both (.d(d), .q1(r[0]), .q2(r[1]), .q3(r[2]), .q4(r[3]));
  Target target (.D(d), .b(1'b1));

  bind leaf Observe observe (.HIDDEN(HIDDEN), .*);
  bind value State states (.STATE(STATE[0]), .*);
  bind Target watch watch (.*);

  initial begin
    repeat (4) begin
      #5;
      if (r !== {d, d, !d, d} || s !== {3{d}}) $stop;
      d = !d;
    end
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
