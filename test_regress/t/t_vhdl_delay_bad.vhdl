-- DESCRIPTION: Verilator: VHDL delays, waits and signal attributes that are errors
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Delays, pulse rejection limits, waits and attributes of signals that VHDL does not allow

entity t is end entity;

architecture sim of t is
  constant c : bit := '0';
  signal c1, c2, s, d : bit;
  signal v : bit_vector(1 downto 0);
  signal b : boolean;
  signal i : integer;
begin
  c1 <= reject 3 ns inertial d after 2 ns;
  c2 <= '1' after 2 ns, '0' after 1 ns when d = '1' else '0';

  p : process
    variable x : bit;
  begin
    s <= '1' after 3 ns, '0' after 3 ns;
    s <= reject 1 inertial '1' after 3 ns;
    s <= '1' after 5;
    if c = '1' then
      s <= '1' after 3 ns, '0' after 2 ns;  -- Legal, as it never runs
    end if;
    wait on c;
    wait on v(i);
    wait on x until s = '1' for 1 ns;
    wait until s = '1' for 5;
    b <= x'stable;
    b <= v(i)'stable;
    b <= s'stable(-1 ns);
    b <= s'stable(3);
    wait;
  end process;
end architecture;
