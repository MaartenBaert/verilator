// DESCRIPTION: Verilator: VHDL entities below a Verilog top with blocks of its own
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

// The audit of the VHDL frontend covers the entities, and says nothing of the blocks here
module t_vhdl_verilog_top (
    input logic clk
);
  logic [3:0] cycle;
  logic [3:0] count;
  logic [3:0] inverted;
  logic [3:0] from_comb;
  logic [3:0] from_star;
  logic [3:0] from_ff;
  logic [3:0] from_always;
  logic [3:0] from_latch;
  logic [7:0] from_generate;
  // verilator lint_off UNUSEDSIGNAL
  logic [3:0] from_divided;
  // verilator lint_on UNUSEDSIGNAL

  initial cycle = 4'd0;
  always @(posedge clk) cycle <= cycle + 4'd1;

  t_vhdl_verilog_top_counter u_counter (
      .clk(clk),
      .d(cycle),
      .q(count),
      .n(inverted)
  );

  always_comb from_comb = count ^ inverted;
  always @(*) from_star = ~inverted;
  always_ff @(posedge clk) from_ff <= count;
  always @(posedge clk) begin
    if (cycle[0]) from_always <= inverted;
  end
  always_latch if (!clk) from_latch = count;

  for (genvar i = 0; i < 2; i = i + 1) begin : g
    logic [3:0] local_n;
    logic [3:0] local_q;
    t_vhdl_verilog_top_counter u_counter (
        .clk(clk),
        .d(from_ff),
        .q(local_q),
        .n(local_n)
    );
    if (i == 0) begin : g_comb
      always_comb from_generate[3:0] = local_q & ~local_n;
    end
    else begin : g_ff
      always_ff @(posedge clk) from_generate[7:4] <= local_q | ~local_n;
    end
  end

  // What the VHDL frontend reports of this one is in the golden file
  t_vhdl_verilog_top_divided u_divided (
      .clk(clk),
      .d(cycle),
      .q(from_divided)
  );

  always @(posedge clk) begin
    if (cycle > 4'd4) begin
      if (count != cycle - 4'd1 || from_comb != 4'hf || from_star != count) $stop;
      if (from_ff != cycle - 4'd2 || from_latch != count) $stop;
      if (from_always != ~(cycle - (cycle[0] ? 4'd3 : 4'd2))) $stop;
      if (from_generate != {cycle - 4'd4, cycle - 4'd3}) $stop;
    end
    if (cycle == 4'd12) begin
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
