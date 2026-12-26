-- DESCRIPTION: Verilator: VHDL-2019 open element of a port keeps the default of that element
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity sub is
  port (
    i : in bit_vector(3 downto 0) := "1000";
    o : out bit_vector(3 downto 0));
end entity;

architecture a of sub is
begin
  o <= i;
end architecture;

entity t is
end entity;

architecture a of t is
  signal x : bit_vector(1 downto 0) := "01";
  signal y : bit_vector(2 downto 0);
  signal z : bit_vector(3 downto 0);
  component sub is
    port (
      i : in bit_vector(3 downto 0) := "0110";
      o : out bit_vector(3 downto 0));
  end component;
begin
  u : entity work.sub
    port map (
      i(3) => open,
      i(2 downto 1) => x,
      i(0) => '0',
      o(3 downto 2) => y(2 downto 1),
      o(1) => open,
      o(0) => y(0));

  -- The default of the component, not of the entity
  v : component sub
    port map (
      i(3) => open,
      i(2 downto 1) => open,
      i(0) => '1',
      o => z);

  process
  begin
    wait for 1 ns;
    assert y = "100" report "open element" severity failure;
    assert z = "0111" report "open element of a component" severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
