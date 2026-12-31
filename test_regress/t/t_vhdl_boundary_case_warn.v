// DESCRIPTION: Verilator: warning for names in another case across the boundary of Verilog and VHDL
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module VMod #(
    parameter Width = 4
) (
    input [Width-1:0] DataIn,
    output [Width-1:0] \Data-Out
);
  assign \Data-Out = DataIn;
endmodule

module vgood (
    input a
);
endmodule

module watch (
    input [3:0] DataIn,
    input hidden
);
endmodule

module unused;
  subunit u (.datain(4'd0), .dataout());
endmodule

module t (
    input [3:0] DataIn,
    output [3:0] DATAOUT,
    output [3:0] q
);
  wire [3:0] q1, q2, q3;
  SubUnit good (.DataIn(DataIn), .DataOut(q1));
  subunit bad (.datain(DataIn), .DataOut(q2));
  SubUnit star (.*);
  // verilator lint_off VHDLCASE
  subunit quiet (DataIn, q3);
  // verilator lint_on VHDLCASE
  Wrap wrap (.A(DataIn), .q(q));
  bind subunit watch w (.hidden(hidden), .*);
endmodule
