// DESCRIPTION: Verilator: the audit of VHDL that Verilog connects
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module t (
    input logic clk,
    input logic [3:0] d,
    output logic [3:0] q,
    output logic [3:0] r2,
    output logic [3:0] s
);
  logic half;
  logic [3:0] r;
  // A race, as the register of the second one runs on the clock that the first one divides
  t_vhdl_audit_verilog_div a (
      .clk(clk),
      .d(d),
      .half(half),
      .r(r)
  );
  t_vhdl_audit_verilog_reg b (
      .clk(half),
      .d(r),
      .q(q)
  );
  inner i (
      .clk(clk),
      .d(d),
      .q(r2)
  );
  for (genvar g = 0; g < 1; ++g) begin : gen
    middle m (
        .clk(clk),
        .d(d),
        .q(s)
    );
  end
endmodule

module inner (
    input logic clk,
    input logic [3:0] d,
    output logic [3:0] q
);
  always_ff @(posedge clk) q <= d;
endmodule

// Only this has the latch
bind inner t_vhdl_audit_verilog_latch latch (
    .en(d[1]),
    .d(d),
    .q()
);

module middle (
    input logic clk,
    input logic [3:0] d,
    output logic [3:0] q
);
  t_vhdl_audit_verilog_reg n (
      .clk(clk),
      .d(d),
      .q(q)
  );
endmodule

// Not part of the design, so nothing is said of what these have
module unused (
    input logic [3:0] d
);
  t_vhdl_audit_verilog_other o (
      .en(d[1]),
      .d(d),
      .q()
  );
endmodule

bind unused t_vhdl_audit_verilog_other bound (
    .en(d[0]),
    .d(d),
    .q()
);
