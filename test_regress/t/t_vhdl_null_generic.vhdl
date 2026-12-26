-- DESCRIPTION: Verilator: VHDL entity with a vector whose width a generic makes 0
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A pipeline stage with a side band of 0, 1 and 4 bits

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
-- A pipeline stage with an optional side band of USER bits
entity stage is
  generic (n : natural := 4);
  port (clk : in std_logic;
        x : in std_logic_vector(n - 1 downto 0) := (others => '0');
        d : in std_logic_vector(3 downto 0);
        o : out std_logic_vector(n - 1 downto 0);
        q : out std_logic_vector(3 downto 0);
        len : out integer);
end entity;
architecture a of stage is
  signal r : std_logic_vector(n + 3 downto 0) := (others => '0');
  signal s : std_logic_vector(n - 1 downto 0) := (others => '0');
  signal cnt : unsigned(n - 1 downto 0) := (others => '0');
  signal any : std_logic;
begin
  process (clk)
    variable t : std_logic_vector(n - 1 downto 0) := (others => '0');
  begin
    if rising_edge(clk) then
      t := x;
      r <= t & d;
      s <= x xor (x'range => '1');
      cnt <= cnt + 1;
    end if;
  end process;
  o <= r(n + 3 downto 4);
  q <= r(3 downto 0);
  any <= '1' when s = (s'range => '0') else '0';
  len <= x'length + s'length + cnt'length;
end architecture;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity t is end entity;
architecture a of t is
  signal clk : std_logic := '0';
  signal d, q0, q1, q4 : std_logic_vector(3 downto 0) := "0000";
  signal x0, o0 : std_logic_vector(-1 downto 0);
  signal x1, o1 : std_logic_vector(0 downto 0) := "1";
  signal x4, o4 : std_logic_vector(3 downto 0) := "1010";
  signal l0, l1, l4 : integer;
begin
  u0 : entity work.stage generic map (n => 0) port map (clk, x0, d, o0, q0, l0);
  u1 : entity work.stage generic map (n => 1) port map (clk, x1, d, o1, q1, l1);
  u4 : entity work.stage generic map (n => 4) port map (clk, x4, d, o4, q4, l4);
  process begin
    d <= "0110"; wait for 1 ns; clk <= '1'; wait for 1 ns;
    assert q0 = "0110" and q1 = "0110" and q4 = "0110" severity failure;
    assert o1 = "1" and o4 = "1010" severity failure;
    assert o0 = x0 severity failure;
    assert l0 = 0 and l1 = 3 and l4 = 12 severity failure;
    wait;
  end process;
end architecture;
