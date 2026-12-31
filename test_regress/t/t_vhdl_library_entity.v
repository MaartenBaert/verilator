// DESCRIPTION: Verilator: an entity that only a Verilog module in a library directory needs
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

// Only the package is looked for, and its file has a module too

module t
  import p::*;
();
  wire q;
  extra u (.q(q));
  initial begin
    #1;
    if (q !== 1'b1 || c !== 1) $stop;  // The entity, not the module in the directory
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
