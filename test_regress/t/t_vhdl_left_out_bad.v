// DESCRIPTION: Verilator: an entity that was left out as the top does not seem to need it
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

// Only the package is looked for, and its file has a module too

module t
  import p::*;
(
    output q,
    output r
);
  extra u (.q(q));
  assign r = c;
endmodule
