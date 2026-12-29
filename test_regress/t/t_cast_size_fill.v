// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0x exp=%0x (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

// verilator lint_off WIDTH

// The width of '1 depends on its context, but the result of a size cast has the width given

module sub #(
    parameter W = 1
) (
    input logic [7:0] in,
    output logic [7:0] out
);
  assign out = in + W'('1);
endmodule

module t;
  localparam [7:0] P = 1'('1);
  logic [3:0] v = 1;
  logic signed [3:0] s = 1;
  logic c = 1;
  logic [7:0] y;
  wire [7:0] o1;
  wire [7:0] o2;
  sub #(1) sub1 (
      1'('1),
      o1
  );
  sub #(2) sub2 (
      2'('1),
      o2
  );

  initial begin
    #1;
    `checkh(o1, 8'h2);
    `checkh(o2, 8'h6);
    `checkh(P, 8'h1);
    y = 1'('1);
    `checkh(y, 8'h1);
    y = 1'(1'('1));
    `checkh(y, 8'h1);
    y = 1'(+'1);
    `checkh(y, 8'h1);
    y = 2'('1);
    `checkh(y, 8'h3);
    // Zeros stay without a warning about the width
    // verilator lint_on WIDTH
    y = c ? 1'('0) : 8'h1;
    // verilator lint_off WIDTH
    `checkh(y, 8'h0);
    y = c ? 1'('1) : 8'h0;
    `checkh(y, 8'h1);
    y = 8'h80 >> 1'('1);
    `checkh(y, 8'h40);
    y = 8'(signed'(1'('1)));
    `checkh(y, 8'hff);
    `checkh(v == 1'('1), 1'b1);
    `checkh(s >= 1'('1), 1'b1);
    `checkh(v inside {1'('1)}, 1'b1);
    `checkh(v == '1, 1'b0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
