// DESCRIPTION: Verilator: Warnings of Verilator that follow from a rule of Verilog
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk,
    output [5:0] q
);
  // The rules hold for this file: BLKSEQ, DECLFILENAME and UNUSEDSIGNAL
  reg blocking;
  leaf u_leaf (
      .clk(clk),
      .q(q)
  );
  if (0) begin : gen_absent
    absent #(.INVERT(1)) u_absent (
        .a(clk),
        .b()
    );
  end
  always @(posedge clk) begin
    blocking = q[0];
    u_leaf.u.mark = 1'b0;
  end
endmodule
