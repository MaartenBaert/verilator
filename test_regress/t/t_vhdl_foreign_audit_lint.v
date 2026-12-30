// DESCRIPTION: Verilator: the audit of VHDL that instantiates Verilog
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module divider (
    input clk,
    output reg half,
    output reg rst,
    output reg [3:0] q
);
  initial half = 1'b0;
  always @(posedge clk) begin
    half <= ~half;
    q <= q + 4'd1;
    rst <= 1'b0;
  end
endmodule
