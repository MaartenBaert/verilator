// DESCRIPTION: Verilator: binds that name constants of an entity of which Verilog sets the generics
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Verilog would find these if the entity did not hide them
localparam [7:0] limit = 1;
localparam [7:0] width = 2;

module check (
    input [7:0] value
);
endmodule

module t;
  sub #(.width(3)) u1 ();
  sub #(.width(4)) u2 ();
  only_verilog #(.width(3)) u4 ();
  only_verilog #(.width(4)) u5 ();
  bind sub check a (.value(limit));
  bind sub check b (.value(WIDTH + value));
  bind only_verilog check c (.value(width));
endmodule
