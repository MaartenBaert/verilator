// DESCRIPTION: Verilator: a default that the wrapper of a library cannot have
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input logic [7:0] a[2] = '{1, 2},
    // verilator lint_off PINMISSING
    input string connected = "text",
    // verilator lint_on PINMISSING
    input int i = 3,
    output int q
);
  assign q = int'(a[0]) + int'(a[1]) + connected.len() + i;
endmodule
