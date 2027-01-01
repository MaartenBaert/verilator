-- DESCRIPTION: Verilator: VHDL test
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
entity t is
  port (clk, d : in std_logic; q, r : out std_logic);
end entity;
architecture rtl of t is
  signal f : std_logic;
  signal s : std_ulogic;
begin
  process (clk) begin
    if rising_edge(clk) then
      f <= force '1';
      s <= d;  -- One driver
    end if;
  end process;
  process (clk) begin
    if rising_edge(clk) then
      s <= not d;  -- The other one
    end if;
  end process;
  q <= f;
  r <= s;
end architecture;
