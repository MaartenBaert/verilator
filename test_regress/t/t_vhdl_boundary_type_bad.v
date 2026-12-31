// DESCRIPTION: Verilator: types of VHDL that Verilog cannot use, and names in a bind that it cannot tell apart
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilator lint_off VHDLCASE

module chk (
    input [7:0] x
);
endmodule

module t (
    input clk
);
  wire [31:0] mem;
  // Verilog cannot index the array, and does not know the elements or literals
  target u1 (.clk(clk), .mem(mem));
  target #(.n(2)) u2 (.*);
  target u3 (.clk(clk), .mem());
  localparam SIZE = $bits(u1.both);
  initial begin
    $display("%x %x", u1.data[2], u2.data);
    $display("%x", u1.both.a);
    $display("%x %x", u2.now_in, u1.now_in == 1);
    $display("%x %t", u1.letter, u1.delay);
    u1.data[1] = 0;
  end
  bind target chk c1 (.x(data[1]));
  bind target chk c2 (.x(8'(plain)));
endmodule
