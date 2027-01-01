// DESCRIPTION: Verilator: default of an input that is not constant
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package pkg;
  int value = 3;
endpackage

module sub (
    input int i = pkg::value
);
endmodule

module t;
  sub u ();
endmodule
