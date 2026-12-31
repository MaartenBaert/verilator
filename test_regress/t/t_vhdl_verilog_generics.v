// DESCRIPTION: Verilator: Verilog sets generics of VHDL entities
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module show (
    output [31:0] oi,
    output ob,
    output ol,
    output [15:0] ov,
    output [7:0] os,
    output [7:0] length,
    output [7:0] char,
    output [31:0] ore
);
  parameter N = 8;
  parameter string T = "";
  // A value may be any constant expression, here also of a parent
  kinds #(
      .i(N * -1000),
      .b(N > 8),
      .l(1'b1),
      .n(N),
      .v({N{1'b1}}),
      .s(-2),
      .t({T}),
      .r(N / 4.0)
  ) u (
      .*
  );
endmodule

module level_v #(
    parameter n = 0
) (
    input [7:0] a,
    output [7:0] y
);
  wire [7:0] below;
  level #(.n(n)) u (
      .a(a),
      .y(below)
  );
  assign y = below + 8'd1;
endmodule

module t;
  reg clk = 0;
  wire [3:0] q4;
  wire [7:0] q8;
  wire [5:0] q6;
  wire [3:0] q[2:4];
  counter u4 (
      clk,
      q4
  );
  counter #(8, -3) u8 (
      clk,
      q8
  );
  counter u6 (
      .clk(clk),
      .q(q6)
  );
  defparam u6.WIDTH = 6; defparam u6.step = 5;
  genvar g;
  for (g = 2; g <= 4; g = g + 1) begin : gen
    wire [g-1:0] narrow;
    counter #(
        .WIDTH(g),
        .step()
    ) u (
        .clk(clk),
        .q(narrow)
    );
    assign q[g] = 4'(narrow);
  end

  wire [31:0] oi[3];
  wire [31:0] ore[3];
  wire [15:0] ov[3];
  wire [7:0] os[3], length[3], char[3];
  wire ob[3], ol[3];
  kinds k0 (
      oi[0],
      ob[0],
      ol[0],
      ov[0],
      os[0],
      length[0],
      char[0],
      ore[0]
  );
  show #(
      .N(12),
      .T("a b")
  ) k1 (
      oi[1],
      ob[1],
      ol[1],
      ov[1],
      os[1],
      length[1],
      char[1],
      ore[1]
  );
  show #(
      .N(3),
      .T("\"\\")
  ) k2 (
      oi[2],
      ob[2],
      ol[2],
      ov[2],
      os[2],
      length[2],
      char[2],
      ore[2]
  );

  wire [7:0] deep;
  level #(3) recursion (
      .a(8'd1),
      .y(deep)
  );

  `define check(got, exp) if ((got) !== (exp)) begin \
    $write("%%Error: %s:%0d: got=%0h exp=%0h\n", `__FILE__, `__LINE__, got, exp); $stop; end

  initial begin
    repeat (20) begin
      #1 clk = 1;
      #1 clk = 0;
    end
    `check(q4, 4'd4)
    `check(q8, -8'sd60)
    `check(q6, 6'd36)
    `check(q[2], 4'd0)
    `check(q[3], 4'd4)
    `check(q[4], 4'd4)
    `check(u8.count, -8'sd60)
    `check(gen[4].u.count, 4'd4)

    `check(oi[0], -32'sd3)
    `check(ob[0], 1'b0)
    `check(ol[0], 1'b0)
    `check(ov[0], 16'h0)
    `check(os[0], 8'hff)
    `check(length[0], 8'd4)
    `check(char[0], "e")
    `check(ore[0], 32'd50)

    `check(oi[1], -32'sd12000)
    `check(ob[1], 1'b1)
    `check(ol[1], 1'b1)
    `check(ov[1], 16'hfff)
    `check(os[1], 8'hfe)
    `check(length[1], 8'd3)
    `check(char[1], "b")
    `check(ore[1], 32'd300)

    `check(oi[2], -32'sd3000)
    `check(ob[2], 1'b0)
    `check(ov[2], 16'h7)
    `check(length[2], 8'd2)
    `check(char[2], "\\")
    `check(ore[2], 32'd75)

    // (((1 + 1) * 3 + 1) * 3 + 1) * 3
    `check(deep, 8'd66)
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
