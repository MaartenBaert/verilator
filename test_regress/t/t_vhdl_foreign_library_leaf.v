// DESCRIPTION: Verilator: Verilog modules of a library for components of VHDL
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module t_vhdl_foreign_library_leaf (
    input [3:0] a,
    output [3:0] y
);
  // Another module of the library
  t_vhdl_foreign_library_sub u_sub[3:0] (.a(a), .y(y));
endmodule
