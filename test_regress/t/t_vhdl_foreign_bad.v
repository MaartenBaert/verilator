// DESCRIPTION: Verilator: components of VHDL that do not fit a Verilog module
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module leaf (
    input a,
    input b,
    inout c,
    input logic d = 1'b1,
    output y,
    output z
);
endmodule

module Twice (
    input a
);
endmodule
module twice (
    input a
);
endmodule

module ports (
    input p,
    input P
);
endmodule
