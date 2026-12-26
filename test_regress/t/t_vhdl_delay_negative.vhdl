-- DESCRIPTION: Verilator: a VHDL delay that is negative at run time
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- GHDL and NVC stop at the assignment with a bound check failure

entity t is end entity;

architecture sim of t is
  signal s : bit;
  signal d : time := 1 ns;
begin
  process
  begin
    s <= '1' after d;
    wait for d;
    report "one";
    d <= d - 2 ns;
    wait for 1 ns;
    report "two";
    s <= '0' after d;
    wait for 1 ns;
    report "not reached" severity failure;
    wait;
  end process;
end architecture;
