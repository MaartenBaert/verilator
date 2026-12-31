// DESCRIPTION: Verilator: a bind in Verilog to an entity that has several modules
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module checker_a (
    input a
);
  final if (a) $display("%m checked");
endmodule

bind leaf checker_a chk (.a(a));
bind no_default checker_a chk (.a(a));
bind open_port checker_a chk (.a(a[0]));
