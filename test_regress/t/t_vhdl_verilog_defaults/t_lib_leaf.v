// DESCRIPTION: Verilator: VHDL entity with its defaults in Verilog and other values in VHDL
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Read for the component in t_wrap
module t_lib_leaf (
    output [7:0] q
);
  only_there u (.q(q));
endmodule
