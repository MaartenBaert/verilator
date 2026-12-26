-- DESCRIPTION: Verilator: VHDL 'event beside other signals of a sensitivity list
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- 'event and the clock edge written with it, where other signals of the sensitivity list also
-- start the process: only the event of the signal itself counts

library ieee;
use ieee.std_logic_1164.all;

entity t is end entity;

architecture sim of t is
  signal clk, rst, d, x, y, r : std_logic := '0';
  signal async_low, async_high, sync, all_q, all_e, x_events, both, comb : integer := 0;

  procedure reg(signal c, i : in std_logic; signal o : out std_logic) is
  begin
    if rising_edge(c) then
      o <= i;
    end if;
  end procedure;
begin
  p_high : process (clk, rst)
  begin
    if rst = '1' then
      async_high <= 0;
    elsif clk'event and clk = '1' then
      async_high <= async_high + 1;
    end if;
  end process;
  p_low : process (rst, clk)
  begin
    if rst = '0' then
      async_low <= 0;
    elsif (clk = '0' and clk'event) then
      async_low <= async_low + 1;
    end if;
  end process;
  p_sync : process (clk, rst)
  begin
    if clk'event and clk = '1' then
      sync <= sync + 1;
    end if;
  end process;
  p_all : process (all)
  begin
    if rst = '1' then
      all_q <= 0;
    elsif rising_edge(clk) then
      all_q <= all_q + 1;
    end if;
    if clk'event then
      all_e <= all_e + 1;
    end if;
  end process;
  p_x : process (x, y)
  begin
    if x'event then
      x_events <= x_events + 1;
      if y'event then
        both <= both + 1;
      end if;
    end if;
  end process;
  p_reg : process (clk, d)
  begin
    reg(clk, d, r);
  end process;

  stimulus : process
  begin
    rst <= '1';
    d <= '1';
    wait for 5 ns;
    clk <= '1';
    wait for 1 ns;
    assert sync = 1 and r = '1' and async_high = 0 severity failure;
    d <= '0';  -- The clock is high, but has no edge
    rst <= '0';
    wait for 1 ns;
    assert sync = 1 and r = '1' and async_high = 0 and all_q = 0 and async_low = 0
      severity failure;
    clk <= '0';
    wait for 1 ns;
    clk <= '1';
    wait for 1 ns;
    assert sync = 2 and r = '0' and async_high = 1 and all_q = 1 and all_e = 3 severity failure;
    clk <= '0';
    rst <= '1';
    wait for 1 ns;
    assert async_high = 0 and all_q = 0 and all_e = 4 and async_low = 1 severity failure;
    rst <= '0';
    x <= '1';
    wait for 1 ns;
    y <= '1';
    wait for 1 ns;
    x <= '0';
    y <= '0';
    wait for 1 ns;
    assert x_events = 2 and both = 1 and async_low = 0 and all_e = 4 severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
