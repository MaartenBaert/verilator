// DESCRIPTION: Verilator: VHDL that instantiates Verilog modules through component declarations
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

// Bounds, directions and the case of names differ from those of the components
module foreign_kinds (
    input Bits,
    input [9:2] Vec,
    input [0:7] UP,
    input signed [7:0] sum_a,
    input [3:0] nibble,
    output [7:0] y_vec,
    output [0:7] y_up,
    output reg [11:0] y_sum,
    output y_bit,
    output unused
);
  assign y_vec = Vec ^ {8{Bits}};
  assign y_up = UP;
  always @* y_sum = sum_a * $signed({1'b0, nibble});
  assign y_bit = ^UP;
  assign unused = 1'b1;
endmodule

// Non-ANSI ports. The clocks and resets pass through in both directions.
module foreign_clock(clk, rst, inner_q, half, gated_rst, q);
  input clk, rst;
  input [3:0] inner_q;
  output half, gated_rst;
  output [3:0] q;
  reg half;
  reg [3:0] q;
  initial half = 1'b0;
  always @(posedge clk or posedge rst) if (rst) half <= 1'b0; else half <= ~half;
  assign gated_rst = rst;
  always @(posedge half or posedge rst) if (rst) q <= 4'd0; else q <= q + inner_q + 4'd1;
endmodule

module foreign_bus (
    input oe,
    input [3:0] d,
    inout [4:1] io,
    output [3:0] seen
);
  assign io = oe ? d : 4'bz;
  assign seen = ~io;
endmodule

// An entity of VHDL below a module of Verilog below VHDL, twice
module foreign_middle (
    input clk,
    input [7:0] d,
    output [7:0] q
);
  wire [7:0] m;
  foreign_inner first (.clk(clk), .d(d), .q(m));
  foreign_inner second (.clk(clk), .d(m), .q(q));
endmodule

module \foreign-Name (
    input \in+1 ,
    output Y,
    output y
);
  assign Y = ~\in+1 ;
  assign y = \in+1 ;
endmodule
