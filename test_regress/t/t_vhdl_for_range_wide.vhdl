-- DESCRIPTION: Verilator: a loop of many iterations is not unrolled
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture test of t is
  subtype big_t is integer range 0 to 5000;
  signal a : std_logic_vector(5000 downto 0) := (0 => '1', 4999 => '1', others => '0');
  signal ones : natural;
  signal first : integer;
begin
  process (a)
    variable n : natural;
  begin
    n := 0;
    for i in big_t loop
      if a(i) = '1' then
        n := n + 1;
      end if;
    end loop;
    ones <= n;
    first <= -1;
    for i in a'range loop
      next when a(i) = '0';
      first <= i;
      exit;
    end loop;
  end process;

  process
  begin
    wait for 1 ns;
    assert ones = 2 and first = 4999 severity failure;
    a(5000) <= '1';
    wait for 1 ns;
    assert ones = 3 and first = 5000 severity failure;
    wait;
  end process;
end architecture;
