// DESCRIPTION: Verilator: entities that a Verilog module cannot instantiate
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module child (
    output q,
    output r
);
  leaf #(.N(3)) u_leaf (
      .q(q),
      .p()
  );
  open_port u_open (
      .a(2'b11),
      .q(r)
  );
endmodule
