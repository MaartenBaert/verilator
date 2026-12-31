// DESCRIPTION: Verilator: an entity that only the rule of a Verilog config names
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module other (
    output q
);
  assign q = 0;
endmodule

module t;
  wire q;
  other u (.q(q));
  initial begin
    #1;
    if (q !== 1) $stop;
    $display("all checks passed");
    $finish;
  end
endmodule

config c;
  design work.t;
  instance t.u use work.leaf;
endconfig
