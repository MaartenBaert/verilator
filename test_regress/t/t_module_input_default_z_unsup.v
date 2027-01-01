// DESCRIPTION: Verilator: z in the default of an input that is compared with z
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// The same as without a default. An assignment of the default in the module would be a driver of
// it there, and a is z then for all instances.
module sub (
    input wire a = 1'bz,
    output logic q
);
  assign q = (a === 1'bz) ? 1'b1 : a;
endmodule

module t (
    output logic [1:0] q
);
  sub u_open (.q(q[0]));
  sub u_own (
      .a(1'b0),
      .q(q[1])
  );
endmodule
