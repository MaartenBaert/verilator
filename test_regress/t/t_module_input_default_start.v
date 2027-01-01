// DESCRIPTION: Verilator: defaults of inputs are there at the start
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Static initializers and initial blocks read them, in modules and in interfaces with a virtual
// interface, for which the ports are no aliases of what the instance connects

`define PORTS \
    input int n = 7, \
    input real r = 2.5, \
    input string s = "def", \
    input logic [7:0] a[2] = '{1, 2}

// All instances leave the inputs open
module child_open (
    `PORTS
);
  int n0 = n;
  real r0 = r;
  string s0 = s;
  logic [7:0] a0 = a[1];
  initial begin
    if (n !== 7 || r != 2.5 || s != "def" || a[1] !== 2) $stop;
    if (n0 !== 7 || r0 != 2.5 || s0 != "def" || a0 !== 2) $stop;
  end
endmodule

interface bus_open (
    `PORTS
);
  int n0 = n;
  real r0 = r;
  string s0 = s;
  logic [7:0] a0 = a[1];
  initial begin
    if (n !== 7 || r != 2.5 || s != "def" || a[1] !== 2) $stop;
    if (n0 !== 7 || r0 != 2.5 || s0 != "def" || a0 !== 2) $stop;
  end
endinterface

// One connects them. What the others have is as a constant in a pin, and that is not always there
// for static initializers, nor arrays for initial blocks.
module child_mixed (
    input bit own,
    `PORTS
);
  initial begin
    if (!own && (n !== 7 || r != 2.5 || s != "def")) $stop;
    #1;
    if (!own && (n !== 7 || r != 2.5 || s != "def" || a[1] !== 2)) $stop;
    if (own && (n !== 1 || r != 1.5 || s != "own" || a[1] !== 9)) $stop;
  end
endmodule

interface bus_mixed (
    `PORTS
);
endinterface

module t;
  int n = 1;
  real r = 1.5;
  string s = "own";
  logic [7:0] a[2] = '{8, 9};

  child_open u_open ();
  child_open u_empty (
      .n(),
      .r(),
      .s(),
      .a()
  );
  bus_open b_open ();
  virtual bus_open v_open = b_open;

  child_mixed u_mixed (.own(1'b0));
  child_mixed u_other (
      .own(1'b1),
      .n(n),
      .r(r),
      .s(s),
      .a(a)
  );
  bus_mixed b_mixed ();
  bus_mixed b_own (
      .n(n),
      .r(r),
      .s(s),
      .a(a)
  );
  virtual bus_mixed v_mixed = b_mixed;
  virtual bus_mixed v_own = b_own;

  initial begin
    if (v_open.n !== 7 || v_open.s != "def" || v_open.a[1] !== 2) $stop;
    if (v_mixed.n !== 7 || v_mixed.s != "def") $stop;
    #1;
    if (v_mixed.n !== 7 || v_mixed.r != 2.5 || v_mixed.s != "def" || v_mixed.a[1] !== 2) $stop;
    if (v_own.n !== 1 || v_own.r != 1.5 || v_own.s != "own" || v_own.a[1] !== 9) $stop;
    #1;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
