// DESCRIPTION: Verilator: Verilog instances of an entity with a generic without a default, which are not in the design
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module unused (
    output q
);
  leaf u_leaf (.q(q));
endmodule

module child (
    output q
);
  parameter USE_LEAF = 0;
  if (USE_LEAF) begin : g
    leaf #(.n(7)) u_leaf (.q(q));
  end
  else begin : g
    assign q = 1;
  end
endmodule
