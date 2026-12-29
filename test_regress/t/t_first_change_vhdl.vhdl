-- DESCRIPTION: Verilator: VHDL part of t_first_change_vhdl
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

entity history is
  port (clk : in std_logic; declared, undeclared : out std_logic);
end entity;

architecture rtl of history is
  signal d : std_logic := '0';
  signal u : std_logic;
  signal n : integer := 0;
begin
  declared <= d;
  undeclared <= u;

  process (clk)
  begin
    if rising_edge(clk) then
      n <= n + 1;
      u <= '0';
      if n = 3 then
        d <= '1';
      end if;
      -- Without an event before the fourth clock edge, at 35 ns; at 45 ns it is 10 ns old
      assert (d'last_event = time'high) = (n < 4) report "last_event" severity failure;
      assert d'stable(12 ns) = (n /= 4) report "stable" severity failure;
    end if;
  end process;
end architecture;
