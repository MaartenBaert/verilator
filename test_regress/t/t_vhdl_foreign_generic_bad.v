// DESCRIPTION: Verilator: generics of a component of VHDL that a Verilog module cannot have
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module leaf #(
    parameter W = 8,
    parameter Depth = 1,
    parameter depth = 2,
    localparam L = 3
) (
    input [W-1:0] d
);
endmodule
