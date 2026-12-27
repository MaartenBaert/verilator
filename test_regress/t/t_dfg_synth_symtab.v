// DESCRIPTION: Verilator: bounded symbol tables in DFG synthesis
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module t (
    input en,
    input [31:0] x,
    output logic y
);
  // Split into its bits, and each of them assigned in a block of its own
  logic [4095:0] q;
  always_comb begin
    begin : loop
      for (int i = 0; i < 2048; ++i) begin
        q[2*i] = x[i%32];
        if (en && i == int'(x[11:0])) disable loop;
      end
    end
    y = q[0];
  end
endmodule
