// DESCRIPTION: Verilator: defaults of the inputs of a library
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

typedef enum logic [1:0] {
  IDLE,
  RUN,
  STOP
} state_t;
typedef struct packed {
  logic [2:0] a;
  logic b;
} pair_t;

`ifndef LIB
module sub #(
    parameter int P = 6
) (
`ifndef HIER
    // C++ has these names, so the library gives the ports others
    input bit alignas = 1'b1,
    input bit namespace = 1'b1,
    output logic [1:0] named,
`endif
    input int num = 3,
    input int par = P,
    input logic [31:0] vec = 7,
    input integer intg = -4,
    input byte byt = -5,
    input longint lng = -64'sd6000000000,
    input time tim = 64'd9,
    input bit [31:0] big_u = 32'hffff_fffe,
    input logic signed [4:0] sgn = -3,
    input bit one = 1'b1,
    input state_t st = STOP,
    input pair_t pr = '{a: 3'd5, b: 1'b1},
    input logic [7:0] sum = 8'(P + 1),
    input logic signed [69:0] wide = -70'sd5,
    input logic [1:0][3:0] packs = '{4'd9, 4'd8},
    input real big = 1e300,
    input real tenth = 0.1,
    input real zero = -0.0,
    input real whole = 3,
    // The wrapper has no default for these
`ifdef HIER
    // verilator lint_off PINMISSING
`endif
    input logic [7:0] a[9:8] = '{8'h12, 8'h34},
    input string str = "a\n\"b\"",
    input real inf = $bitstoreal(64'h7ff0000000000000),
    // verilator lint_on PINMISSING
    output int num_o,
    output int par_o,
    output logic [31:0] vec_o,
    output integer intg_o,
    output byte byt_o,
    output longint lng_o,
    output time tim_o,
    output bit [31:0] big_u_o,
    output logic signed [4:0] sgn_o,
    output bit one_o,
    output state_t st_o,
    output pair_t pr_o,
    output logic [7:0] sum_o,
    output logic signed [69:0] wide_o,
    output logic [1:0][3:0] packs_o,
    output real big_o,
    output real tenth_o,
    output real zero_o,
    output real whole_o,
    output logic [15:0] a_o,
    output int len_o,
    output real inf_o
);
  /*verilator hier_block*/
`ifndef HIER
  assign named = {alignas, namespace};
`endif
  assign num_o = num;
  assign par_o = par;
  assign vec_o = vec;
  assign intg_o = intg;
  assign byt_o = byt;
  assign lng_o = lng;
  assign tim_o = tim;
  assign big_u_o = big_u;
  assign sgn_o = sgn;
  assign one_o = one;
  assign st_o = st;
  assign pr_o = pr;
  assign sum_o = sum;
  assign wide_o = wide;
  assign packs_o = packs;
  assign big_o = big;
  assign tenth_o = tenth;
  assign zero_o = zero;
  assign whole_o = whole;
  assign inf_o = inf;
  assign a_o = {a[9], a[8]};
  assign len_o = str.len();
endmodule
`endif

`ifndef SUB
`ifdef LIB
`define SUB_NAME libsub
`else
`define SUB_NAME sub
`endif
module t;
  int num = 1;
  int num_o, num_own;
  int par = 1;
  int par_o, par_own;
  logic [31:0] vec = 1;
  logic [31:0] vec_o, vec_own;
  integer intg = 1;
  integer intg_o, intg_own;
  byte byt = 1;
  byte byt_o, byt_own;
  longint lng = 1;
  longint lng_o, lng_own;
  time tim = 1;
  time tim_o, tim_own;
  bit [31:0] big_u = 1;
  bit [31:0] big_u_o, big_u_own;
  logic signed [4:0] sgn = 1;
  logic signed [4:0] sgn_o, sgn_own;
  bit one = 1;
  bit one_o, one_own;
  state_t st = state_t'(1);
  logic [1:0] st_o, st_own;
  pair_t pr = pair_t'(1);
  pair_t pr_o, pr_own;
  logic [7:0] sum = 1;
  logic [7:0] sum_o, sum_own;
  logic signed [69:0] wide = 1;
  logic signed [69:0] wide_o, wide_own;
  logic [1:0][3:0] packs = 1;
  logic [1:0][3:0] packs_o, packs_own;
  real big_o, big_own;
  real tenth_o, tenth_own;
  real zero_o, zero_own;
  real whole_o, whole_own;
  real r = 1.5;
  logic [7:0] a[9:8] = '{8'd1, 8'd2};
  string str = "four";
  logic [15:0] a_o, a_own;
  int len_o, len_own;
  real inf_o, inf_own;
`ifdef LIB
  bit no = 0;
  wire [1:0] named_o, named_own;
`endif
  `SUB_NAME u_open (
`ifdef LIB
      .named(named_o),
`endif
      .a(a),
      .str(str),
      .inf(r),
      .num_o(num_o),
      .par_o(par_o),
      .vec_o(vec_o),
      .intg_o(intg_o),
      .byt_o(byt_o),
      .lng_o(lng_o),
      .tim_o(tim_o),
      .big_u_o(big_u_o),
      .sgn_o(sgn_o),
      .one_o(one_o),
      .st_o(st_o),
      .pr_o(pr_o),
      .sum_o(sum_o),
      .wide_o(wide_o),
      .packs_o(packs_o),
      .big_o(big_o),
      .tenth_o(tenth_o),
      .zero_o(zero_o),
      .whole_o(whole_o),
      .a_o(a_o),
      .len_o(len_o),
      .inf_o(inf_o)
  );
  `SUB_NAME u_own (
`ifdef LIB
      .__SYM__alignas(no),
      .__SYM__namespace(no),
      .named(named_own),
`endif
      .num(num),
      .par(par),
      .vec(vec),
      .intg(intg),
      .byt(byt),
      .lng(lng),
      .tim(tim),
      .big_u(big_u),
      .sgn(sgn),
      .one(one),
      .st(st),
      .pr(pr),
      .sum(sum),
      .wide(wide),
      .packs(packs),
      .big(r),
      .tenth(r),
      .zero(r),
      .whole(r),
      .a(a),
      .str(str),
      .inf(r),
      .num_o(num_own),
      .par_o(par_own),
      .vec_o(vec_own),
      .intg_o(intg_own),
      .byt_o(byt_own),
      .lng_o(lng_own),
      .tim_o(tim_own),
      .big_u_o(big_u_own),
      .sgn_o(sgn_own),
      .one_o(one_own),
      .st_o(st_own),
      .pr_o(pr_own),
      .sum_o(sum_own),
      .wide_o(wide_own),
      .packs_o(packs_own),
      .big_o(big_own),
      .tenth_o(tenth_own),
      .zero_o(zero_own),
      .whole_o(whole_own),
      .a_o(a_own),
      .len_o(len_own),
      .inf_o(inf_own)
  );

  initial begin
    #1;
`ifdef LIB
    if (named_o !== 2'b11 || named_own !== 0) $stop;
`endif
    if (num_o !== 3 || num_own !== 1) $stop;
    if (par_o !== 6 || par_own !== 1) $stop;
    if (vec_o !== 7 || vec_own !== 1) $stop;
    if (intg_o !== -4 || intg_own !== 1) $stop;
    if (byt_o !== -5 || byt_own !== 1) $stop;
    if (lng_o !== -64'sd6000000000 || lng_own !== 1) $stop;
    if (tim_o !== 9 || tim_own !== 1) $stop;
    if (big_u_o !== 32'hffff_fffe || big_u_own !== 1) $stop;
    if (sgn_o !== -3 || sgn_own !== 1) $stop;
    if (one_o !== 1 || one_own !== 1) $stop;
    if (st_o !== STOP || st_own !== 1) $stop;
    if (pr_o !== 4'b1011 || pr_own !== 1) $stop;
    if (sum_o !== 7 || sum_own !== 1) $stop;
    if (wide_o !== -5 || wide_own !== 1) $stop;
    if (packs_o !== 8'h98 || packs_own !== 1) $stop;
    if ($realtobits(big_o) !== $realtobits(1e300) || big_own != 1.5) $stop;
    if ($realtobits(tenth_o) !== $realtobits(0.1) || tenth_own != 1.5) $stop;
    if ($realtobits(zero_o) !== $realtobits(-0.0) || zero_own != 1.5) $stop;
    if ($realtobits(whole_o) !== $realtobits(3.0) || whole_own != 1.5) $stop;
    if (a_own !== 16'h0102 || len_own !== 4 || inf_own != 1.5) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
`endif
