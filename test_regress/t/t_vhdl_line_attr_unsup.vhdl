-- DESCRIPTION: Verilator: Attributes of a VHDL line
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

use std.textio.all;

entity t is
end entity;

architecture sim of t is
begin
  process
    variable l : line;
    variable c : l'element;
  begin
    write(l, string'("abc"));
    wait;
  end process;
end architecture;
