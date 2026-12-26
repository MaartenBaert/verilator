-- DESCRIPTION: Verilator: VHDL 'H' and 'L' on elements and slices of a released vector
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A generate that pulls up each line of a bus, beside a process that drives it

library ieee; use ieee.std_logic_1164.all;
entity t is end entity;
architecture a of t is signal b, c, d, e : std_logic_vector(3 downto 0); signal x, y : std_logic;
signal en : std_logic := '1';
begin
  b(0) <= 'H'; b(1) <= 'L'; b(3 downto 2) <= "HL";
  g : for i in c'range generate c(i) <= 'H'; end generate;
  d(2 downto 1) <= (others => 'H');
  p : process begin
    b <= "ZZZZ"; c <= "ZZZZ"; d <= "ZZZZ"; wait for 1 ns;
    assert to_x01(b) = "1001" and to_x01(c) = "1111"
      and to_x01(d(2 downto 1)) = "11" report "rel" severity failure;
    b <= "0110"; c <= "0Z0Z"; d <= "Z0Z0"; wait for 1 ns;
    assert to_x01(b) = "0110" report "b" severity failure;
    assert to_x01(c) = "0101" report "c" severity failure;
    assert to_x01(d(2 downto 1)) = "01" report "d" severity failure;
    wait;
  end process;
end architecture;
