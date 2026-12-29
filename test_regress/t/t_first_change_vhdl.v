// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Blocks from VHDL do not run at the start because of t_first_change, as the frontend decides that.
// The signals do have a value from their declaration, also for the blocks in Verilog.

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

`timescale 1ns / 1ps

module t;
  logic clk = 0;
  always #5 clk = !clk;

  wire declared, undeclared;
  history u_history (
      .clk(clk),
      .declared(declared),
      .undeclared(undeclared)
  );

  int n_declared = 0;
  always @(declared) n_declared = n_declared + 1;
  int n_undeclared = 0;
  always @(undeclared) n_undeclared = n_undeclared + 1;

  initial begin
    #32;
    `checkd(n_declared, 0);
    `checkd(n_undeclared, 1);
    #70;
    `checkd(n_declared, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
