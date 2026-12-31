-- DESCRIPTION: Verilator: names that VHDL-2008 reserves only for PSL
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity sequence is
  generic (default : natural := 3);
  port (
    clk, assume, cover : in std_logic;
    property : out std_logic_vector(3 downto 0)
  );
end entity sequence;

architecture strong of sequence is
  signal default_s, restrict, vunit : std_logic := '0';
  function fairness (sequence : std_logic) return std_logic is
    variable default : std_logic;
  begin
    default := not sequence;
    return default;
  end function fairness;
begin
  restrict <= assume and cover;
  strong : vunit <= fairness(restrict);
  process (clk)
    variable cover : std_logic;
  begin
    if rising_edge(clk) then
      cover := vunit;
      default_s <= cover;
    end if;
  end process;
  property <= (default => '1', 0 => default_s, 1 => restrict, others => '0');
end architecture strong;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity t;

architecture sim of t is
  signal clk, a, b : std_logic := '0';
  signal p : std_logic_vector(3 downto 0);
begin
  u : entity work.sequence port map (clk => clk, assume => a, cover => b, property => p);
  check : process
  begin
    wait for 1 ns;
    clk <= '1';
    wait for 1 ns;
    assert p = "1001" severity failure;
    clk <= '0';
    a <= '1';
    b <= '1';
    wait for 1 ns;
    assert p = "1011" severity failure;
    clk <= '1';
    wait for 1 ns;
    assert p = "1010" severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;
