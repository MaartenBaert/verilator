// DESCRIPTION: Verilator: defaults of the inputs of a hierarchical block
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module block (
    input logic clk,
    input logic en = 1'b1,
    input logic [69:0] v = 70'h12_3456789a_bcdef012,
    input logic signed [7:0] s = -3,
    output logic [3:0] count = 0,
    output logic [69:0] vo,
    output logic signed [7:0] so
);
  /*verilator hier_block*/
  always @(posedge clk) if (en) count <= count + 1;
  assign vo = v;
  assign so = s;
endmodule

module t;
  logic clk = 0;
  logic en = 0;
  logic [69:0] v = 70'd5;
  logic signed [7:0] s = 8'sd4;
  wire [3:0] c_open, c_empty, c_own;
  wire [69:0] v_open, v_empty, v_own;
  wire signed [7:0] s_open, s_empty, s_own;
  block u_open (
      .clk(clk),
      .count(c_open),
      .vo(v_open),
      .so(s_open)
  );
  block u_empty (
      .clk(clk),
      .en(),
      .v(),
      .s(),
      .count(c_empty),
      .vo(v_empty),
      .so(s_empty)
  );
  block u_own (
      .clk(clk),
      .en(en),
      .v(v),
      .s(s),
      .count(c_own),
      .vo(v_own),
      .so(s_own)
  );
  initial begin
    repeat (6) #1 clk = ~clk;
    #1;
    if (c_open !== 3 || v_open !== 70'h12_3456789a_bcdef012 || s_open !== -3) $stop;
    if (c_empty !== 3 || v_empty !== v_open || s_empty !== s_open) $stop;
    if (c_own !== 0 || v_own !== 5 || s_own !== 4) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
