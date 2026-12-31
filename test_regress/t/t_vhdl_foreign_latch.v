// DESCRIPTION: Verilator: initial values of VHDL latches whose output may come back through Verilog
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module latch_path (
    input a,
    input d,
    output r
);
  assign r = a & d;
endmodule

module t;
  reg [3:0] en = 4'b0000;
  reg [3:0] d = 4'b0000;
  wire [3:0] part, arr, rec, func, port_q;
  wire back;

  latches u_latches (.*);

  task check(input [20:0] want);
    #1;
    if ({part, arr, rec, func, port_q, back} !== want) begin
      $write("%%Error: %b %b %b %b %b %b, not %b\n", part, arr, rec, func, port_q, back, want);
      $stop;
    end
  endtask

  initial begin
    check(21'b1010_1001_1011_0111_0110_1);
    d = 4'b0101;  // All are closed
    check(21'b1010_1001_1011_0111_0110_1);
    en = 4'b0001;
    check(21'b0110_0101_1011_0111_0110_1);
    en = 4'b1010;
    check(21'b0101_0101_1101_0111_0110_1);
    d = 4'b1000;
    check(21'b0100_0101_1000_0111_0110_0);
    en = 4'b0100;
    check(21'b0100_0101_1000_1000_1000_0);
    en = 4'b0000;
    d = 4'b1111;
    check(21'b0100_0101_1000_1000_1000_0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
