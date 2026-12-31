-- DESCRIPTION: Verilator: messages while the generics that Verilog sets are found
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity outer is
  generic (n : natural := 0);
  port (q : out bit_vector(3 downto 0));
end entity outer;

architecture rtl of outer is
  component middle is
    generic (n : integer);
    port (q : out bit_vector(3 downto 0));
  end component;
begin
  u : middle generic map (n => n + 1) port map (q => q);
end architecture rtl;

entity inner is
  generic (n : natural := 0);
  port (q : out bit_vector(3 downto 0));
end entity inner;

architecture rtl of inner is
begin
  assert n /= 3 report "inner has 3" severity error;
  q <= (others => '1') when n = 2 else (others => '0');
end architecture rtl;
