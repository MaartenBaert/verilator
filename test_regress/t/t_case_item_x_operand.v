// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

// The X of a select out of bounds, as an operand in a case item, is not compared itself

module t;
  logic [9:0] r = 10'b10_0110_1011;
  logic signed [9:0] s = -2;
  logic [3:0] m[5] = '{1, 9, 3, 4, 5};
  logic [3:0] i;
  logic [3:0] u = 3;
  logic [2:0] a, b, c, d, e, f, g;

  always_comb begin
    case (1'b1)
      r[i+:3] >= 5: a = 1;
      r[i+:3] == 3 && r[i]: a = 2;
      default: a = 0;
    endcase
    case (4'd5)
      4'(r[i+:3]): b = 1;
      r[i+:3] + 4'd1: b = 2;
      m[3'(i)]: b = 3;
      default: b = 0;
    endcase
    casez (3'b111)
      r[i+:3]: c = 1;
      3'b?0?: c = 2;
      default: c = 0;
    endcase
    case (r[i+:3]) inside
      3'd7: d = 1;
      3'd3: d = 2;
      default: d = 0;
    endcase
    case (3'(s >>> i)) inside
      3'd7: e = 1;
      [3'd1 : 3'd6]: e = 2;
      default: e = 0;
    endcase
    case (u) inside
      [r[i+:2] : r[i+:3]]: f = 1;
      default: f = 0;
    endcase
  end

  always_comb begin
    case (1'b1)
      u[0] ? r[i+:3] == 5 : 1'b0: g = 1;
      1'(r[i+:3] == 3'd3): g = 2;
      r[i] ? 1'b0 : u[2]: g = 3;
      default: g = 0;
    endcase
  end

  // Reference
  logic [2:0] part;
  logic [2:0] shifted;

  initial begin
    for (int n = 0; n < 8; ++n) begin
      i = 4'(n);
      #1;
      for (int k = 0; k < 3; ++k) part[k] = r[n+k];
      shifted = 3'(s >>> n);
      `checkd(a, part >= 5 ? 1 : part == 3 ? 2 : 0);
      `checkd(b, part == 5 ? 1 : part == 4 ? 2 : (n < 5 && m[n] == 5) ? 3 : 0);
      `checkd(c, part == 7 ? 1 : 0);
      `checkd(d, part == 7 ? 1 : part == 3 ? 2 : 0);
      `checkd(e, shifted == 7 ? 1 : shifted != 0 ? 2 : 0);
      `checkd(g, part == 5 ? 1 : part == 3 ? 2 : 0);
      `checkd(f, u >= part[1:0] && u <= part ? 1 : 0);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
