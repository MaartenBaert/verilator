// DESCRIPTION: Verilator: ports of a Verilog module that are numbers or booleans in the component
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module leaf (
    input integer i,
    input int n,
    input signed [31:0] s,
    input [31:0] u,
    input b,
    input bit c,
    input real r,
    input integer di = 42,
    input bit db = 1'b1,
    input real dr = 1.25,
    input oe,
    output integer oi,
    output int q,
    output signed [31:0] os,
    output [31:0] ou,
    output ob,
    output logic oc,
    output real r4,
    output integer odi,
    output odb,
    output real odr,
    inout [31:0] io,
    inout iob
);
  assign oi = i + 1;
  assign q = n * 2;
  assign os = s >>> 1;
  assign ou = u - 1;
  assign ob = !b;
  assign oc = c;
  assign r4 = r / 4.0;
  assign odi = di;
  assign odb = db;
  assign odr = dr;
  assign io = oe ? i : 'z;
  assign iob = oe ? b : 1'bz;
endmodule
