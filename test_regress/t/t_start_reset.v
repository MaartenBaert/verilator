// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// A register with an asynchronous reset or set that is active at the start has its value from
// there on, as in synthesized logic

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

// Registers with a reset active high and low, on both edges of the clock
module regs (
    input clk,
    input rst,
    input rst_n
);
  localparam ACTIVE = 1'b0;
  int a = 9;
  int b = 9;
  int c = 9;
  int d = 9;
  int e = 9;
  int f = 9;
  always @(posedge clk or posedge rst) if (rst) a <= 5; else a <= 7;
  always_ff @(posedge clk, negedge rst_n) if (~rst_n) b <= 5; else b <= 7;
  always @(negedge clk or posedge rst) if (rst == 1'b1) c <= 5; else c <= 7;
  always @(negedge rst_n or negedge clk) begin : named
    integer i;
    if (rst_n == ACTIVE) for (i = 0; i <= 5; i = i + 1) d <= i;
    else d <= 7;
  end
  // Several assignments that each have the reset
  always @(posedge clk or negedge rst_n) begin
    if (!rst_n) e <= 5;
    else e <= 7;
    if (!rst_n) f <= 5;
    else if (e == 7) f <= 8;
  end
endmodule

// Reset and set
module both (
    input clk,
    input rst,
    input set_n
);
  int q = 9;
  always @(posedge clk or posedge rst or negedge set_n)
    if (rst) q <= 5;
    else if (!set_n) q <= 6;
    else q <= 7;
endmodule

module t;
  logic clk = 0;
  logic one = 1;
  logic zero = 0;

  // Where the reset comes from
  logic init_rst;
  logic init_rst_n;
  initial init_rst = 1;
  initial init_rst_n = 0;
  logic late_rst = 0;
  logic late_rst_n = 1;
  initial late_rst = 1;
  initial late_rst_n = 0;
  logic [1:0] vec_rst;
  assign vec_rst = {~zero, 1'b0};
  logic never_set_rst_n /*verilator public_flat*/;  // No X with two states, so 0

  regs u_decl (clk, one, zero);
  regs u_init (clk, init_rst, init_rst_n);
  regs u_late (clk, late_rst, late_rst_n);
  regs u_logic (clk, ~zero, ~one);
  regs u_vec (clk, vec_rst[1], ~vec_rst[1]);
  regs u_const (clk, 1'b1, 1'b0);
  regs u_off (clk, zero, one);
  regs u_const_off (clk, 1'b0, 1'b1);
  both u_rst (clk, one, one);
  both u_set (clk, zero, zero);
  both u_rst_set (clk, one, zero);
  both u_none (clk, zero, one);
  int never = 9;
  always @(posedge clk or negedge never_set_rst_n) if (!never_set_rst_n) never <= 5;

  // These are no resets, so nothing runs at the start
  int n[8] = '{default: 0};
  always @(posedge one) if (one) n[0]++;  // The only edge is the clock
  always @(posedge clk or posedge one) n[1]++;  // Not tested
  always @(posedge clk or negedge zero) if (zero) n[2]++;  // Tested at the other level
  always @(posedge clk or posedge one) begin  // Something else is assigned
    n[3]++;
    if (one) n[3]++;
  end
  always @(posedge clk or posedge one) if (zero) n[4]++; else if (one) n[4]++;  // Not first
  always @(posedge one or negedge one) if (one) n[5]++; else n[5]++;  // Both edges of a clock
  always @(posedge clk or posedge one) if (zero) n[6]++;
  // The clock is tested last
  always @(posedge one or posedge zero) if (zero) n[7]++; else if (one) n[7]++;

  // verilog_format: off
`define checkregs(u, v)   `checkd(u.a, v); `checkd(u.b, v); `checkd(u.c, v); `checkd(u.d, v); `checkd(u.e, v); `checkd(u.f, v)
  // verilog_format: on

  initial begin
    #1;
    repeat (2) begin
      `checkregs(u_decl, 5);
      `checkregs(u_init, 5);
      `checkregs(u_late, 5);
      `checkregs(u_logic, 5);
      `checkregs(u_vec, 5);
      `checkregs(u_const, 5);
      `checkd(u_rst.q, 5);
      `checkd(u_set.q, 6);
      `checkd(u_rst_set.q, 5);
      `checkd(never, 5);
      if (!clk && $time == 1) begin
        `checkregs(u_off, 9);
        `checkregs(u_const_off, 9);
        `checkd(u_none.q, 9);
        foreach (n[i]) `checkd(n[i], 0);
      end
      // Edges of the clock change nothing
      clk = 1;
      #1;
      clk = 0;
      #1;
    end
    `checkd(u_off.a, 7);
    `checkd(u_off.d, 7);
    `checkd(u_const_off.b, 7);
    `checkd(u_none.q, 7);
    // The registers leave the reset
    one = 0;
    zero = 1;
    init_rst = 0;
    init_rst_n = 1;
    #1;
    `checkregs(u_decl, 5);
    `checkregs(u_init, 5);
    clk = 1;
    #1;
    `checkd(u_decl.a, 7);
    `checkd(u_init.b, 7);
    `checkd(u_init.d, 5);
    clk = 0;
    #1;
    `checkd(u_init.d, 7);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
