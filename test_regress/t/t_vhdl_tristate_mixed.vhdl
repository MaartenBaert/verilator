-- DESCRIPTION: Verilator: VHDL signal driven by a concurrent assignment and a process that waits
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Both release the signal at times

library ieee; use ieee.std_logic_1164.all;
entity t is end entity;
architecture a of t is signal x, a, oe : std_logic := '0'; signal y : std_logic;
signal z : std_logic_vector(1 downto 0);
begin
  y <= a when oe = '1' else 'Z';
  z <= (others => a) when oe = '1' else "ZZ";
  p : process begin
    y <= 'Z'; z <= "ZZ"; wait for 1 ns; oe <= '1'; a <= '1'; wait for 1 ns;
    assert y = '1' and z = "11" severity failure;
    oe <= '0'; wait for 1 ns; y <= '1'; z <= "1Z"; wait for 1 ns;
    assert y = '1' and z(1) = '1' severity failure;
    y <= '0'; z <= "0Z"; wait for 1 ns; assert y = '0' and z(1) = '0' severity failure; y <= 'Z';
    z <= "ZZ"; oe <= '1'; wait for 1 ns; assert y = '1' and z = "11" severity failure;
    wait;
  end process;
end architecture;
