// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// The first value of a signal without a declared one runs the blocks that list it, also if it is 0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module runs (
    input s,
    output int n
);
  initial n = 0;
  always @(s) n = n + 1;
endmodule

module t;
  logic clk = 0;
  always #5 clk = !clk;

  typedef struct {logic [3:0] a; logic b;} pair_t;
  pair_t pair;
  logic [7:0] mem[4];
  logic by_reg, by_initial, by_task;
  logic declared = 0;
  bit two_states;
  wire of_const = 1'b0;
  wire of_declared = declared;

  task set(output logic o);
    o = 0;
  endtask

  initial by_initial = 0;
  always @(posedge clk) begin
    by_reg <= 0;
    two_states <= 0;
    pair.b <= 0;
    mem[1] <= 0;
    set(by_task);
  end

  // Made from signals with a value, without a clock
  logic declared1 = 1;
  wire inverted = !declared1;
  logic [2:0] by_always;
  always @* by_always = {1'b0, declared, 1'b1};
  logic array[2];
  assign array[0] = 0;
  assign array[1] = declared;
  logic [1:0] by_loop;
  always_comb for (int i = 0; i < 2; ++i) by_loop[i] = !declared1;
  // Also from one without, or only from constants
  wire partly = declared & by_reg;
  logic [1:0] const_loop;
  always_comb for (int i = 0; i < 2; ++i) const_loop[i] = 0;

  int n[15];
  runs u0 (by_reg, n[0]);
  runs u1 (by_initial, n[1]);
  runs u2 (by_task, n[2]);
  runs u3 (declared, n[3]);
  runs u4 (two_states, n[4]);
  runs u5 (of_const, n[5]);
  runs u6 (of_declared, n[6]);
  runs u7 (pair.b, n[7]);
  runs u8 (inverted, n[8]);
  runs u9 (by_always[1], n[9]);
  runs u10 (array[1], n[10]);
  runs u11 (by_loop[1], n[11]);
  runs u12 (partly, n[12]);
  runs u13 (const_loop[1], n[13]);
  runs u14 (!declared1, n[14]);
  int n_mem = 0;
  always @(mem[1]) n_mem = n_mem + 1;

  // With an edge in the list it is a register, which does not run before an edge
  logic never;
  int n_mixed = 0;
  always @(posedge clk or never) n_mixed = n_mixed + 1;
  int n_mixed2 = 0;
  always @(never or negedge clk) n_mixed2 = n_mixed2 + 1;

  // Also with a condition, which is never true here
  logic condition = 0;
  int n_iff = 0;
  always @(by_initial iff condition) n_iff = n_iff + 1;

  // Declared 1, so a copy has the same edges
  logic clk1 = 1;
  always #5 clk1 = !clk1;
  logic copy;
  always @(clk1) copy <= clk1;
  int edges = 0;
  always @(posedge copy) edges = edges + 1;

  // The process is waiting when the 'initial' above gives the value
  logic delayed = 0;
  always @(by_initial) delayed <= #1 !by_initial;

  // A net with three states
  logic drive;
  wire tri_net = drive ? by_reg : 1'bz;
  always @(posedge clk) drive <= 1;
  logic [3:0] n_tri = 0;
  always @(tri_net) n_tri = n_tri + 1;

  // A net with a delay gets its first value later
  wire #3 late = !declared;
  logic [3:0] n_late = 0;
  always @(late) n_late = n_late + 1;

  // The clocking event of an assertion and the like is no list, also if a block has the same one
  int n_assert = 0;
  assert property (@(by_initial) 0) else n_assert = n_assert + 1;
  int n_cover = 0;
  cover property (@(by_initial) 1) n_cover = n_cover + 1;
  int n_same = 0;
  always @(by_initial) n_same = n_same + 1;

  initial begin
    #32;
    `checkd(n[0], 1);
    `checkd(n[1], 1);
    `checkd(n[2], 1);
    `checkd(n[3], 0);
    `checkd(n[4], 0);
    `checkd(n[5], 1);
    `checkd(n[6], 0);
    `checkd(n[7], 1);
    `checkd(n[8], 0);
    `checkd(n[9], 0);
    `checkd(n[10], 0);
    `checkd(n[11], 0);
    `checkd(n[12], 1);
    `checkd(n[13], 1);
    `checkd(n[14], 0);
    `checkd(n_mem, 1);
    `checkd(n_mixed, 3);
    `checkd(n_mixed2, 3);
    `checkd(n_iff, 0);
    `checkd(n_assert, 0);
    `checkd(n_cover, 0);
    `checkd(n_same, 1);
    `checkd(edges, 3);
    `checkd(delayed, 1);
    `checkd(n_late, 1);
    `checkd(n_tri, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
