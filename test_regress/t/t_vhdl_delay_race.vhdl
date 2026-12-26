-- DESCRIPTION: Verilator: VHDL waits that end at the time of a delayed update
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- What a process sees at the very time of a delayed update: the update is in the first delta of
-- that time, in which the waits that end then resume, and what a clock edge of it causes is one
-- delta later (IEEE 1076-2008 14.7.5.3).

library ieee;
use ieee.std_logic_1164.all;

entity t is end entity;

architecture sim of t is
  signal clk, s, d, late, never : std_logic := '0';
  signal count, now_reg, delayed_reg, delayed_reg_q, z, n : integer := 0;
  signal hold : time := 0 ns;
  signal done : boolean_vector(0 to 2) := (others => false);
begin
  clk <= not clk after 5 ns when now < 100 ns;

  registers : process (clk)
  begin
    if rising_edge(clk) then
      count <= count + 1;
      now_reg <= count + 1;
      delayed_reg <= count + 1 after 10 ns;  -- Due at the next edge, which samples the new value
      delayed_reg_q <= delayed_reg;
    end if;
  end process;

  same_process : process
  begin
    s <= '1' after 5 ns;
    wait for 5 ns;
    assert s = '1' and clk = '1' and count = 0 severity failure;
    wait for 0 ns;
    assert count = 1 severity failure;
    s <= '0' after 10 ns;
    wait for 10 ns;
    assert s = '0' and count = 1 and delayed_reg = 1 and delayed_reg_q = 0 severity failure;
    wait for 0 ns;
    assert count = 2 and delayed_reg_q = 1 severity failure;
    -- A plain assignment deletes what is pending, a later one too
    never <= '1' after 3 ns;
    wait for 1 ns;
    never <= '0';
    wait for 0 ns;
    s <= '1' after 2 ns, '0' after 4 ns;
    wait for 3 ns;
    assert s = '1' severity failure;
    wait for 1 ns;
    assert s = '0' severity failure;
    done(0) <= true;
    wait;
  end process;

  -- The wait starts before the assignment whose update it sees
  early : process
  begin
    wait for 12 ns;
    assert d = '1' and late = '0' severity failure;
    wait for 0 ns;
    assert late = '1' severity failure;
    done(1) <= true;
    wait;
  end process;
  driver : process
  begin
    wait for 9 ns;
    d <= '1' after 3 ns;
    wait for 3 ns;
    late <= '1';
    wait until rising_edge(clk) for 3 ns;  -- An edge at the time of the timeout
    assert now = 15 ns and clk'event and clk = '1' and count = 1 severity failure;
    done(2) <= true;
    wait;
  end process;

  -- A run-time delay, zero at first
  runtime : process
  begin
    for i in 0 to 3 loop
      n <= i + 1 after hold, i + 11 after hold + 1 ns;
      wait for 0 ns;
      if i = 0 then
        assert n = 1 severity failure;
      end if;
      hold <= i * 2 ns;
      wait for hold + 1 ns;
    end loop;
    assert n = 14 and now = 10 ns severity failure;
    n <= 0 after hold;
    wait for hold;
    assert n = 0 severity failure;
    wait;
  end process;

  watch : process (never)
  begin
    assert never = '0' severity failure;
  end process;

  finish : process
  begin
    wait for 60 ns;
    assert done = (true, true, true) report "a process did not end" severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
