// DESCRIPTION: Verilator: An index is self-determined, whatever is subtracted from it to
// map it to the declared range
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Maarten Baert
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [2:0] i, j, sum, inv;
  logic signed [2:0] s, neg;
  logic [8:1] down1;
  logic [1:8] up1;
  logic [0:15] up0;
  logic [15:0] down0;
  logic [3:-4] low;
  logic [11:-8] wide;
  logic [3:0] mem[8:1];
  logic [0:15][3:0] elems;
  assign sum = i + j;
  assign inv = ~i;
  assign neg = -s;

  // verilog_format: off
`define check(got, exp) if ((got) !== (exp)) begin \
    $display("%%Error: %s:%0d: i=%0d j=%0d s=%0d got=%b exp=%b", `__FILE__, `__LINE__, i, j, s, got, exp); $stop; end
  // verilog_format: on

  initial begin
    down1 = 8'b0110_1001;
    up1 = 8'b0110_1001;
    up0 = 16'h8421;
    down0 = 16'h4321;
    low = 8'b0110_1011;
    wide = 20'h00400;
    for (int k = 1; k <= 8; ++k) mem[k] = 4'(k);
    elems = 64'h0123_4567_89ab_cdef;
    for (int c = 0; c < 512; ++c) begin
      {i, j, s} = 9'(c);
      #1;
      // Compared with the same select, but only in range, as other reads are 'x
      if (inv != 0) `check(down1[~i], down1[inv]);
      `check(up0[~i], up0[inv]);
      `check(low[-s], low[neg]);
      `check(elems[i+j], elems[sum]);
      `check(up0[(i+j)+:2], up0[sum+:2]);
      if (sum != 0) begin
        `check(down1[i+j], down1[sum]);
        `check(up1[i+j], up1[sum]);
        `check(mem[i+j], mem[sum]);
        `check(down0[(i+j)-:2], down0[sum-:2]);
        mem[i+j] = 4'(c);
        `check(mem[sum], 4'(c));
        down1[i+j] = c[1];
        `check(down1[sum], c[1]);
      end
    end
    // Constants
    `check(wide[3'd2], 1'b1);
    `check(wide[3'd7+3'd3], 1'b1);
    `check(wide[3'd2+:2], 2'b01);
    `check(wide[3'd2-:2], 2'b10);
    `check(wide[2'd2+:2], 2'b01);
    `check(low[-3'sd2], 1'b0);
    `check(low[-3'sd1], 1'b1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
