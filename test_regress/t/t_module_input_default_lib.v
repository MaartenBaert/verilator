// DESCRIPTION: Verilator: defaults of the inputs of a library
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`ifndef LIB
module sub #(
    parameter int P = 6
) (
    // C++ has these names, so the library gives the ports others
    input bit alignas = 1'b1,
    input bit namespace = 1'b1,
    input bit regular = 1'b1,
    input logic [7:0] sum = 8'(P + 1),
    input logic signed [69:0] wide = -70'sd5,
    input logic [1:0][3:0] packs = '{4'd9, 4'd8},
    input real big = 1e300,
    input real tenth = 0.1,
    input real zero = -0.0,
    // The wrapper has no default for these
    input logic [7:0] a[9:8] = '{8'h12, 8'h34},
    input string str = "a\n\"b\"",
    input real inf = $bitstoreal(64'h7ff0000000000000),
    output logic [2:0] bits,
    output logic [7:0] sum_o,
    output logic signed [69:0] wide_o,
    output logic [7:0] packs_o,
    output logic [63:0] big_o,
    output logic [63:0] tenth_o,
    output logic [63:0] zero_o,
    output logic [15:0] a_o,
    output int len_o,
    output logic [63:0] inf_o
);
  assign bits = {alignas, namespace, regular};
  assign sum_o = sum;
  assign wide_o = wide;
  assign packs_o = packs;
  assign big_o = $realtobits(big);
  assign tenth_o = $realtobits(tenth);
  assign zero_o = $realtobits(zero);
  assign a_o = {a[9], a[8]};
  assign len_o = str.len();
  assign inf_o = $realtobits(inf);
endmodule

`else

module t;
  bit no = 0;
  logic [7:0] sum = 8'd3;
  logic signed [69:0] wide = 70'sd4;
  logic [1:0][3:0] packs = 8'h21;
  real r = 1.5;
  logic [7:0] a[9:8] = '{8'd1, 8'd2};
  string str = "four";
  wire [2:0] bits, own_bits;
  wire [7:0] sum_o, own_sum, packs_o, own_packs;
  wire signed [69:0] wide_o, own_wide;
  wire [63:0] big_o, tenth_o, zero_o, inf_o, own_big, own_tenth, own_zero, own_inf;
  wire [15:0] a_o, own_a;
  int len_o, own_len;
  libsub u_open (
      .a(a),
      .str(str),
      .inf(r),
      .bits(bits),
      .sum_o(sum_o),
      .wide_o(wide_o),
      .packs_o(packs_o),
      .big_o(big_o),
      .tenth_o(tenth_o),
      .zero_o(zero_o),
      .a_o(a_o),
      .len_o(len_o),
      .inf_o(inf_o)
  );
  libsub u_own (
      .__SYM__alignas(no),
      .__SYM__namespace(no),
      .regular(no),
      .sum(sum),
      .wide(wide),
      .packs(packs),
      .big(r),
      .tenth(r),
      .zero(r),
      .a(a),
      .str(str),
      .inf(r),
      .bits(own_bits),
      .sum_o(own_sum),
      .wide_o(own_wide),
      .packs_o(own_packs),
      .big_o(own_big),
      .tenth_o(own_tenth),
      .zero_o(own_zero),
      .a_o(own_a),
      .len_o(own_len),
      .inf_o(own_inf)
  );

  initial begin
    #1;
    if (bits !== 3'b111 || sum_o !== 7 || wide_o !== -5 || packs_o !== 8'h98) $stop;
    if (big_o !== $realtobits(1e300) || tenth_o !== $realtobits(0.1)) $stop;
    if (zero_o !== 64'h80000000_00000000) $stop;
    if (own_bits !== 0 || own_sum !== 3 || own_wide !== 4 || own_packs !== 8'h21) $stop;
    if (own_big !== $realtobits(r) || own_tenth !== own_big || own_zero !== own_big) $stop;
    if (own_a !== 16'h0102 || own_len !== 4 || own_inf !== own_big) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
`endif
