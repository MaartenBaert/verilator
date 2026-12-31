// DESCRIPTION: Verilator: VHDL units that only a Verilog module needs
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module t;
  reg [3:0] a = 4'b0011;
  wire [3:0] y;
  inverter u (.a(a), .y(y));
  initial begin
    #1;
    if (y !== 4'b0110) $stop;
    $display("all checks passed");
    $finish;
  end
endmodule
