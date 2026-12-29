// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0h exp=%0h\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  bit [7:0] a, b;
  bit [69:0] wa, wb;
  initial begin
    for (int i = 0; i < 4; ++i) begin
      for (int j = 0; j < 4; ++j) begin
        a = 8'(i);
        b = 8'(j);
        wa = 70'(i) << 66;
        wb = 70'(j) << 66;
        #1;
        `checkh(a !=? b, i != j);
        `checkh(a ==? b, i == j);
        `checkh(!(a ==? b), i != j);
        `checkh(!(a !=? b), i == j);
        `checkh(wa !=? wb, i != j);
        `checkh(!(wa ==? wb), i != j);
        `checkh(!(a inside {b}), i != j);
      end
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
