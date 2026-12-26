-- DESCRIPTION: Verilator: VHDL 'H' beside a driver that releases the signal
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Any other driver overrides a concurrent 'H' or 'L'; a logical operator never gives 'Z'

library ieee; use ieee.std_logic_1164.all;
entity dev is port (sda : inout std_logic; pull : in std_logic; seen : out std_logic); end entity;
architecture a of dev is begin
  sda <= '0' when pull = '1' else 'Z';
  seen <= to_x01(sda);
end architecture;
library ieee; use ieee.std_logic_1164.all;
entity t is end entity;
architecture a of t is
  signal x, sda, idle : std_logic; signal y : std_logic_vector(0 to 0);
  signal z : std_logic_vector(3 downto 0); signal b : std_logic_vector(7 downto 0);
  signal p1, p2, s1, s2 : std_logic := '0'; signal v : std_logic_vector(3 downto 0) := "1000";
  signal m, n, q : boolean;
begin
  x <= 'H'; y <= "H"; z <= "HLLH"; b <= (others => 'H'); sda <= 'H'; idle <= 'H';
  d1 : entity work.dev port map (sda, p1, s1);
  d2 : entity work.dev port map (sda, p2, s2);
  m <= (v and "1Z1Z") = "1000";
  n <= (v or "Z0Z1") = "1001" or v(2) = '1';
  q <= not (v xor "00ZZ") = "0111" or v /= "1000";
  drv : process begin
    x <= 'Z'; y <= "Z"; z <= "ZZZZ"; b <= (others => 'Z');
    wait for 1 ns;
    assert to_x01(x) = '1' and to_x01(y) = "1" and to_x01(z) = "1001"
      and to_x01(b) = x"ff" severity failure;
    x <= '0'; y <= "0"; z <= "Z1Z0"; b <= x"0f";
    wait for 1 ns;
    assert x = '0' and y = "0" and to_x01(z) = "1100" and b = x"0f" severity failure;
    x <= 'Z'; y <= "Z"; z <= "00ZZ"; b <= "ZZZZ0000";
    wait for 1 ns;
    assert to_x01(x) = '1' and to_x01(y) = "1" and to_x01(z) = "0001"
      and to_x01(b) = x"f0" severity failure;
    wait;
  end process;
  process begin
    wait for 1 ns; assert s1 = '1' and s2 = '1' and to_x01(idle) = '1' and m severity failure;
    p1 <= '1'; wait for 1 ns; assert s1 = '0' and s2 = '0' and sda = '0' severity failure;
    p2 <= '1'; p1 <= '0'; wait for 1 ns; assert s1 = '0' and s2 = '0' severity failure;
    p2 <= '0'; v <= "0000"; wait for 1 ns; assert s1 = '1' and s2 = '1' and not m severity failure;
    wait;
  end process;
end architecture;
