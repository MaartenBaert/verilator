// DESCRIPTION: Verilator: a bind in a file from a library directory to an entity that has several modules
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

module checker_b (
    input a
);
endmodule

module other (
    input a
);
  bind leaf checker_a chk (.a(a));
  bind unused checker_b chk_b (.a(a));
endmodule
