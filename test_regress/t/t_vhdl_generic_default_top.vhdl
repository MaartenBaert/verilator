-- DESCRIPTION: Verilator: VHDL default that does not fit, of an entity that is neither instantiated nor the top
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity sub is
  generic (n : positive := 2);  -- Too small for the slice
  port (x : in bit_vector(n - 1 downto 0); q : out bit_vector(2 downto 0));
end entity;

architecture rtl of sub is
begin
  q <= x(2 downto 0);
end architecture;

entity t is
end entity;

architecture sim of t is
  signal x : bit_vector(2 downto 0) := "101";
  signal q : bit_vector(2 downto 0);
begin
  never : if false generate
    u : entity work.sub port map (x(1 downto 0), q);
  end generate;
  q <= not x;

  process
  begin
    wait for 1 ns;
    assert q = "010" severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
