// DESCRIPTION: Verilator: an entity that only a Verilog module in a library directory needs
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

// It may not take the place of the entity

module leaf (
    output q
);
  assign q = 0;
endmodule
