// DESCRIPTION: Verilator: names in another case across the boundary of Verilog and VHDL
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
  // VHDL below Verilog below VHDL
  subunit u (.DATAIN(DataIn), .dataout(\Data-Out ));
endmodule

module Watch (
    input [3:0] DataIn,
    input HIDDEN
);
  reg [3:0] seen;
  always @(DataIn) seen = DataIn;
  final begin
    if (seen !== 4'h7 || HIDDEN !== 1'b1) $stop;
    $display("bound");
  end
endmodule

module Probe (
    input [3:0] a,
    input b
);
  final if (a !== 4'h7 || b !== 1'b1) $stop;
endmodule

module t;
  reg [3:0] DataIn = 4'h3;
  wire [3:0] DATAOUT;
  wire [3:0] q1, q2, q3, q4;
  wire r1, r2;

  SubUnit exact (.DataIn(DataIn), .DataOut(q1));
  SUBUNIT upper (.datain(DataIn), .DATAOUT(q2));
  Subunit star (.*);
  subunit place (DataIn, q3);
  \Ext-Q esc (.\In-1 (DataIn[0]), .Q(r1), .plain(r2));
  Wrap wrap (.a(DataIn), .Q(q4));

  bind SUBUNIT Watch watch (.*);
  bind subUnit Probe probe (.a(DATAIN), .b(Hidden));

  initial begin
    #1;
    if (q1 !== 4'hc || q2 !== 4'hc || q3 !== 4'hc || DATAOUT !== 4'hc) $stop;
    if (r1 !== 1'b1 || r2 !== 1'b0) $stop;
    if (q4 !== 4'hc) $stop;
    DataIn = 4'h7;
    #1;
    if (q1 !== 4'h8 || DATAOUT !== 4'h8 || q4 !== 4'h8) $stop;
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
