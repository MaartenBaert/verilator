-- DESCRIPTION: Verilator: VHDL concurrent statements that read the time or an event
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A concurrent statement that reads the time, or tests an event, runs on the events of its
-- signals only and not as time goes on (IEEE 1076-2008 11.5, 11.6)

library ieee;
use ieee.std_logic_1164.all;

entity t is end entity;

architecture sim of t is
  signal clk, d : std_logic := '0';
  signal b1, b2 : boolean := false;
  signal i, j : integer := 0;
  signal at, since : time := 0 ns;
begin
  clk <= not clk after 5 ns when now < 60 ns;

  b1 <= now > 20 ns;  -- Reads no signal, so it runs once
  b2 <= now > 20 ns and clk = '1';
  at <= now when d = '1';
  since <= d'last_event when clk = '1' else 0 ns;
  with clk select i <= now / 1 ns when '1', 2 when others;
  with now > 20 ns select j <= 1 when true, 2 when others;

  -- The data changes 2 ns before the edge at 25 ns, and 1 ns after the one at 35 ns
  setup : assert not (rising_edge(clk) and d'last_event < 3 ns)
    report "setup at " & integer'image(now / 1 ns) severity note;
  level : assert not (clk'event and clk = '1' and d = '1')
    report "high at " & integer'image(now / 1 ns) severity note;

  data : process
  begin
    wait for 12 ns;
    d <= '1';
    wait for 11 ns;
    d <= '0';
    wait for 13 ns;
    d <= '1';
    wait;
  end process;

  check : process
  begin
    wait for 13 ns;
    assert at = 12 ns and since = 0 ns and i = 2 severity failure;
    wait for 3 ns;
    assert since = 3 ns and i = 15 severity failure;
    wait for 3 ns;
    assert since = 3 ns and i = 15 severity failure;
    wait for 3 ns;  -- 22 ns
    assert not b1 and not b2 and j = 2 and at = 12 ns severity failure;
    wait for 5 ns;
    assert b2 and since = 2 ns and i = 25 severity failure;
    wait for 10 ns;
    assert at = 36 ns and not b1 and j = 2 severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
