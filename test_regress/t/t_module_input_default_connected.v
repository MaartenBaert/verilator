// DESCRIPTION: Verilator: the default of an input does not change what an instance connects
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package pkg;
  typedef struct packed {
    logic [2:0] a;
    logic b;
  } pair_t;
  typedef struct {
    int a;
    logic [3:0] b;
  } loose_t;
  typedef enum logic [1:0] {
    IDLE,
    RUN,
    STOP
  } state_t;
endpackage

class box;
  int i;
endclass

interface bus (
    input logic en = 1'b1,
    input logic [3:0] tag = 4'd7
);
  logic [4:0] both;
  assign both = {en, tag};
endinterface

module counter (
    input logic clk,
    input logic en = 1'b1,
    output logic [3:0] count = 0
);
  always @(posedge clk) if (en) count <= count + 1;
endmodule

module many #(
    parameter int W = 4,
    parameter logic [7:0] D = 5
) (
    input logic [7:0] v = D + 1,
    input logic [7:0] f = triple(W),
    input logic signed [7:0] s = -3,
    input pkg::pair_t p = '{a: 3'd5, b: 1'b1},
    input pkg::state_t e = pkg::STOP,
    output logic [31:0] q
);
  function automatic logic [7:0] triple(input int x);
    triple = 0;
    for (int i = 0; i < x; ++i) triple += 3;
  endfunction
  assign q = {v, f, s, p, 2'b00, e};
endmodule

module aggregates (
    input logic [3:0] a[0:2] = '{1, 2, 3},
    input pkg::loose_t u = '{a: 40, b: 5},
    input real r = 2.5,
    input string t = "default",
    output logic [31:0] q
);
  assign q = {a[0], a[1], a[2], u.b, 8'(u.a), 4'(int'(r * 2.0)), 4'(t.len())};
endmodule

// The type of the input itself is no use of its value
module queries (
    input bit [3:0] a = 4'($bits(a)),
    input bit [3:0] b = 4'($left(b)),
    input logic [5:2] c = 4'($size(c) + $high(c) + $low(c)),
    input logic signed [7:0] d = type(d)'(9'h1f0),
    input logic [3:0] e[5:1] = '{default: 4'($left(e) + $bits(e))},
    output logic [31:0] q
);
  assign q = {a, b, c, d, e[1], e[5], 4'd0};
endmodule

// What a pin cannot have as it is. Only the bits that are 0 or 1 count.
module handles (
    input box b = null,
    input virtual bus v = null,
    input chandle c = null,
    input logic [7:0] z = 8'bzz01_xx11,
    input wire pulled = 1'bz,
    output logic [2:0] nulls,
    output logic [3:0] bits
);
  assign nulls = {b == null, v == null, c == null};
  assign bits = {z[5:4], z[1:0]};
endmodule

module star (
    output logic [31:0] q
);
  logic [7:0] v = 8'd1;
  logic [7:0] f = 8'd2;
  logic signed [7:0] s = 8'sd3;
  pkg::pair_t p = '0;
  pkg::state_t e = pkg::RUN;
  many u (.*);
endmodule

module t;
  logic clk = 0;
  logic never = 0;
  logic later = 0;
  logic [3:0] steps = 0;
  wire [3:0] c_open, c_never, c_later;
  counter u_open (
      .clk(clk),
      .count(c_open)
  );
  counter u_never (
      .clk(clk),
      .count(c_never),
      .en(never)
  );
  counter u_later (
      .clk(clk),
      .count(c_later),
      .en(later)
  );
  always @(posedge clk) begin
    steps <= steps + 1;
    if (steps == 3) later <= 1;
  end

  logic [7:0] v = 8'd9;
  logic [7:0] f = 8'd8;
  logic signed [7:0] s = 8'sd7;
  pkg::pair_t p = '0;
  pkg::state_t e = pkg::IDLE;
  wire [31:0] q_open, q_param, q_empty, q_own, q_star;
  wire [31:0] q_array[1:0];
  many u_many (.q(q_open));
  many #(
      .W(2),
      .D(8)
  ) u_param (
      .q(q_param)
  );
  many u_empty (
      .v(),
      .f(),
      .s(),
      .p(),
      .e(),
      .q(q_empty)
  );
  many u_own (
      .v(v),
      .f(f),
      .s(s),
      .p(p),
      .e(e),
      .q(q_own)
  );
  many u_array[1:0] (.q(q_array));
  star u_star (q_star);

  logic [3:0] a[0:2] = '{7, 8, 9};
  pkg::loose_t u = '{a: 1, b: 2};
  real r = 1.5;
  string str = "own";
  wire [31:0] g_open, g_own;
  aggregates u_aggregates (.q(g_open));
  aggregates u_aggregates_own (
      .a(a),
      .u(u),
      .r(r),
      .t(str),
      .q(g_own)
  );

  logic [3:0] two = 4'd2;
  wire [31:0] t_open, t_own;
  queries u_queries (.q(t_open));
  queries u_queries_own (
      .a(two),
      .b(two),
      .c(two),
      .d(s),
      .e('{1, 2, 3, 4, 5}),
      .q(t_own)
  );

  box mine = new;
  virtual bus mine_bus = b_own;
  logic [7:0] mine_z = 8'h20;
  wire [2:0] n_open, n_own;
  wire [3:0] z_open, z_own;
  handles u_handles (
      .nulls(n_open),
      .bits(z_open)
  );
  handles u_handles_own (
      .b(mine),
      .v(mine_bus),
      .z(mine_z),
      .nulls(n_own),
      .bits(z_own)
  );

  logic [3:0] tag = 4'd2;
  bus b_open ();
  bus b_own (
      .en(never),
      .tag(tag)
  );

  initial begin
    repeat (16) #1 clk = ~clk;
    #1;
    if (c_open !== 8 || c_never !== 0 || c_later !== 4) $stop;
    if (q_open !== 32'h060cfdb2 || q_empty !== q_open) $stop;
    if (q_array[0] !== q_open || q_array[1] !== q_open) $stop;
    if (q_param !== 32'h0906fdb2) $stop;
    if (q_own !== 32'h09080700 || q_star !== 32'h01020301) $stop;
    if (g_open !== 32'h12352857 || g_own !== 32'h78920133) $stop;
    if (t_open !== 32'h43bf0990 || t_own !== 32'h22207510) $stop;
    if (n_open !== 3'b111 || n_own !== 3'b001) $stop;
    if (z_open !== 4'b0111 || z_own !== 4'b1000) $stop;
    if (b_open.both !== 5'h17 || b_own.both !== 5'h02) $stop;
    if (never !== 0 || tag !== 2 || v !== 9 || a[0] !== 7 || u.a !== 1 || str != "own") $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
