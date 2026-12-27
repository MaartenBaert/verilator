-- DESCRIPTION: Verilator: an alias of part of a signal in a sensitivity list and a wait
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture a of t is
  signal v : std_logic_vector(7 downto 0) := (others => '0');
  alias top : std_logic is v(7);
  alias low : std_logic_vector(3 downto 0) is v(3 downto 0);
  alias low1 : std_logic is low(1);
  signal tops, lows, ones, waits, untils : integer := 0;
begin
  process begin tops <= tops + 1; wait on top; end process;
  process begin lows <= lows + 1; wait on low; end process;
  process begin ones <= ones + 1; wait on low1; end process;
  process begin wait on top; waits <= waits + 1; end process;
  process begin wait until top = '1'; untils <= untils + 1; end process;

  process begin
    wait for 1 ns;
    v(4) <= '1';  -- No alias covers this bit
    wait for 1 ns;
    assert tops = 1 and lows = 1 and ones = 1 and waits = 0 and untils = 0 severity failure;
    v(7) <= '1';
    wait for 1 ns;
    assert tops = 2 and lows = 1 and ones = 1 and waits = 1 and untils = 1 severity failure;
    v(1) <= '1';
    wait for 1 ns;
    assert tops = 2 and lows = 2 and ones = 2 and waits = 1 and untils = 1 severity failure;
    v(7) <= '0';
    wait for 1 ns;
    assert tops = 3 and waits = 2 and untils = 1 severity failure;
    wait;
  end process;
end architecture;
