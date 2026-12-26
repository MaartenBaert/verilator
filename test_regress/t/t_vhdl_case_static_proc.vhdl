-- DESCRIPTION: Verilator: VHDL case alternatives in a procedure that a constant selector rules out
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The body has a return in an alternative, so that the rest of it depends on the case

library ieee; use ieee.std_logic_1164.all;
entity s is generic (n : integer); port (a : in std_logic_vector(7 downto 0); clk : in std_logic;
q : out std_logic_vector(15 downto 0)); end entity;
architecture a of s is
  procedure pr(variable r : inout std_logic_vector(15 downto 0); x : in std_logic_vector;
  k : in integer) is
    constant m : integer := n;
  begin
    case m is
      when 1 => r(7 downto 0) := x; return;
      when 2 => r(15 downto 8) := x;
      when 3 => r(8 * m + 7 downto 8 * m) := x; return;
      when others => r(8 * m - 1 downto 8 * m - 8) := x;
    end case;
    if k > 0 then return; end if;
    case n is when 2 => r(0) := '1'; when 100 to 100000 => r(n downto n - 3) := "0000";
    when others => null; end case;
  end procedure;
begin
  process (clk) variable v : std_logic_vector(15 downto 0) := (others => '0'); begin
    if rising_edge(clk) then v := (others => '0'); pr(v, a, 0); q <= v; end if; end process;
end architecture;
library ieee; use ieee.std_logic_1164.all;
entity t is end entity;
architecture a of t is signal clk : std_logic := '0'; signal q1, q2 : std_logic_vector(15 downto 0);
begin u1 : entity work.s generic map (1) port map (x"a6", clk, q1);
u2 : entity work.s generic map (2) port map (x"a6", clk, q2);
  process begin wait for 1 ns; clk <= '1'; wait for 1 ns;
  assert q1 = x"00a6" and q2 = x"a601" severity failure; report "done"; wait; end process;
  end architecture;
