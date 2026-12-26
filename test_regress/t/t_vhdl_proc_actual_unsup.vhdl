-- DESCRIPTION: Verilator: actuals of VHDL procedures without a form in the frontend
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Actuals of procedures that are legal but have no form in the frontend

use std.textio.all;

entity t is end entity;

architecture sim of t is
  signal s : integer;
  procedure p(signal o : out integer; a : integer := 1; b : integer := 2) is
  begin
    o <= a + b after 1 ns;
  end procedure;
begin
  process
    variable l : line;
  begin
    p(s, 3, b => open);
    write(l, now, right, 0, min);
    wait;
  end process;
end architecture;
