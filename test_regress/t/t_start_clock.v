// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// A clock has no edge at the start, rising or falling. Its first value is the one after the
// 'initial' blocks have run up to their first wait and logic has settled.

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module count (
    input logic c
);
  int rise = 0;
  int fall = 0;
  int both = 0;
  always @(posedge c) rise <= rise + 1;
  always @(negedge c) fall <= fall + 1;
  always @(posedge c or negedge c) both <= both + 1;
endmodule

// Edges of a clock that logic makes of 'c'
module derived (
    input logic c
);
  typedef struct packed {logic a, k, b;} rec_t;
  rec_t r;
  logic [2:0] v;
  logic en = 1;
  logic held;
  logic q;
  assign r = {1'b0, ~c, 1'b1};
  assign v[0] = c;
  assign v[2:1] = ~v[1:0];
  always_latch if (!c) held = en;
  always_comb
    case (c)
      1'b0: q = 1;
      default: q = 0;
    endcase
  count same (c);
  count inv (~c);
  count rec (r.k);
  count vec (v[2]);
  count gate (c & held);
  count comb (q);
endmodule

module t;
  logic decl0 = 0;
  logic decl1 = 1;
  logic init0;
  logic init1;
  logic decl1_init0 = 1;
  logic decl0_init1 = 0;
  logic twice;
  initial begin
    init0 = 0;
    init1 = 1;
    decl1_init0 = 0;
    decl0_init1 = 1;
    twice = 0;
    twice = 1;
  end

  derived d_decl0 (decl0);
  derived d_decl1 (decl1);
  derived d_init0 (init0);
  derived d_init1 (init1);
  derived d_decl1_init0 (decl1_init0);
  derived d_decl0_init1 (decl0_init1);
  derived d_twice (twice);

  // A list of levels sees that an 'initial' block changes a declared value
  int changes = 0;
  always @(decl1_init0) changes <= changes + 1;

  // An event control in an 'initial' block waits for a later edge
  int woken = 0;
  initial begin
    @(posedge init1);
    woken = woken + 1;
  end
  initial begin
    @(negedge init0);
    woken = woken + 1;
  end

  // Rising and falling edges, for a clock and for its inverse
  // verilog_format: off
`define checkcount(u, r, f) `checkd(u.rise, r); `checkd(u.fall, f); `checkd(u.both, (r) + (f))
`define checkall(u, r, f)   `checkcount(u.same, r, f); `checkcount(u.vec, r, f);   `checkcount(u.inv, f, r); `checkcount(u.rec, f, r); `checkcount(u.comb, f, r)
  // verilog_format: on

  initial begin
    #1;
    `checkall(d_decl0, 0, 0);
    `checkall(d_decl1, 0, 0);
    `checkall(d_init0, 0, 0);
    `checkall(d_init1, 0, 0);
    `checkall(d_decl1_init0, 0, 0);
    `checkall(d_decl0_init1, 0, 0);
    `checkall(d_twice, 0, 0);
    `checkcount(d_init0.gate, 0, 0);
    `checkcount(d_init1.gate, 0, 0);
    `checkd(changes, 1);
    `checkd(woken, 0);
    decl0 = ~decl0;
    decl1 = ~decl1;
    init0 = ~init0;
    init1 = ~init1;
    decl1_init0 = ~decl1_init0;
    decl0_init1 = ~decl0_init1;
    twice = ~twice;
    #1;
    `checkall(d_decl0, 1, 0);
    `checkall(d_decl1, 0, 1);
    `checkall(d_init0, 1, 0);
    `checkall(d_init1, 0, 1);
    `checkall(d_decl1_init0, 1, 0);
    `checkall(d_decl0_init1, 0, 1);
    `checkall(d_twice, 0, 1);
    `checkcount(d_init0.gate, 1, 0);
    `checkcount(d_init1.gate, 0, 0);
    `checkd(changes, 2);
    `checkd(woken, 0);
    init0 = 0;
    init1 = 1;
    #1;
    `checkall(d_init0, 1, 1);
    `checkall(d_init1, 1, 1);
    `checkcount(d_init0.gate, 1, 1);
    `checkcount(d_init1.gate, 1, 0);
    `checkd(woken, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
