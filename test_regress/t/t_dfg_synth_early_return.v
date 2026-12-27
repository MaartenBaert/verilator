// DESCRIPTION: Verilator: Combinational logic that jumps out of nested branches
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  logic [7:0] x = 8'd1;
  logic [7:0] cyc = 0;

  // The statement after the outer branch runs unless both conditions hold
  function automatic logic [2:0] two(input logic a, input logic b);
    if (a) begin
      if (b) return 3'd1;
    end
    return 3'd6;
  endfunction

  function automatic logic [2:0] three(input logic a, input logic b, input logic c);
    logic [2:0] r = 3'd2;
    if (!a) begin
      r = 3'd3;
      if (b) begin
        r = 3'd4;
        if (c) return r;
      end
      else return 3'd5;
    end
    return r + 3'd1;
  endfunction

  logic [2:0] y2, y3, y4, z2, z3;

  always_comb y2 = two(x[0], x[1]);
  always_comb y3 = three(x[2], x[3], x[4]);
  always_comb begin : blk
    y4 = 3'd0;
    if (x[5]) begin
      y4 = 3'd2;
      if (x[6]) disable blk;
    end
    y4[0] = 1'b1;
  end

  assign z2 = (x[0] && x[1]) ? 3'd1 : 3'd6;
  assign z3 = x[2] ? 3'd3 : !x[3] ? 3'd5 : x[4] ? 3'd4 : 3'd5;

  always @(posedge clk) begin
    if (y2 !== z2 || y3 !== z3 || y4 !== {1'b0, x[5], !(x[5] && x[6])}) begin
      $write("%%Error: x=%b y2=%0d z2=%0d y3=%0d z3=%0d y4=%0d\n", x, y2, z2, y3, z3, y4);
      $stop;
    end
    x <= {x[6:0], x[7] ^ x[5] ^ x[4] ^ x[3]};
    cyc <= cyc + 1;
    if (cyc == 99) begin
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
