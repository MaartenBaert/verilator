-- DESCRIPTION: Verilator: VHDL inertial, transport and rejecting delays
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Every kind of delayed assignment under a pseudo-random input. The times and values of the
-- events of each target give a checksum, whose expected value GHDL and NVC both compute.

library ieee;
use ieee.std_logic_1164.all;
use ieee.math_real.all;

entity t is end entity;

architecture sim of t is
  type state_t is (idle, run, stop);
  type rec_t is record
    a : std_logic;
    n : integer;
  end record;
  type sums_t is array (0 to 18) of integer;
  signal x : std_logic := '0';
  signal idx : integer := 0;
  signal d : time := 2 ns;
  signal i1, tr, rj, w, mix, ct, cr, cw, cc, pd, cz, rd, sl : std_logic := '0';
  signal s : state_t := idle;
  signal r : rec_t := ('0', 5);
  signal rl : real := 0.5;
  signal ii : integer := 0;
  signal tm : time := 4 ns;
  signal sum : sums_t := (others => 0);

  procedure add(signal h : inout integer; v : integer) is
  begin
    h <= (h * 31 + now / 1 ps + v) mod 1000003;
  end procedure;
  procedure add(signal h : inout integer; v : std_logic) is
  begin
    if v = '1' then
      add(h, 1);
    else
      add(h, 0);
    end if;
  end procedure;
  procedure drive(signal o : out std_logic; signal i : in std_logic; constant after_t : time) is
  begin
    o <= i after after_t;
  end procedure;
  procedure pulses(signal o : out std_logic; constant period : time) is
  begin
    for k in 1 to 3 loop
      o <= '1', '0' after period / 2;
      wait for period;
    end loop;
    wait;
  end procedure;
begin
  -- Concurrent assignments and procedure calls
  ct <= transport x after 3 ns;
  cr <= reject 1 ns inertial x after 3 ns;
  cw <= x after 3 ns, not x after 7 ns;
  cc <= x after 2 ns when idx = 0 else not x after 1 ns, x after 5 ns;
  with idx select sl <= transport x after 1 ns when 0 | 1, not x after 4 ns when others;
  tm <= d * 2 after 1 ns;
  drive(pd, x, 1500 ps);
  pulses(cz, 6 ns);

  stimulus : process
    variable seed1 : positive := 7;
    variable seed2 : positive := 11;
    variable u : real;
  begin
    for k in 1 to 200 loop
      uniform(seed1, seed2, u);
      wait for integer(u * 60.0) * 100 ps;
      x <= not x;
      if k mod 7 = 0 then
        idx <= (idx + 1) mod 4;
      end if;
      if k mod 13 = 0 then
        d <= integer(u * 4.0) * 1 ns;  -- Also zero
      end if;
    end loop;
    wait for 20 ns;
    assert sum = (92233, 312088, 301469, 389904, 525756, 312088, 301469, 16367, 173959, 38457, 995015, 289316, 306447, 963303, 982635, 15557, 661479, 415360, 871235)
      report "wrong events" severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;

  sequential : process (x)
  begin
    i1 <= x after 3 ns;
    tr <= transport x after 3 ns;
    rj <= reject 1 ns inertial x after 3 ns;
    w <= x after 1 ns, not x after 2 ns, x after 6 ns;
    rd <= x after d;
    r.a <= x after 1 ns;
    r.n <= r.n + 1 after 2 ns;
    ii <= ii + 1 after 1 ns when x = '1' else ii + 2 after 4 ns;
    if x = '1' then
      mix <= '1';  -- Deletes what is pending
      s <= run after 1 ns, stop after 2 ns;
      rl <= rl * 2.0 after 1 ns;
    else
      mix <= '0' after 4 ns;
      s <= idle after 3 ns;
      rl <= 1.25 after 3 ns;
    end if;
  end process;

  process begin add(sum(0), i1); wait on i1; end process;
  process begin add(sum(1), tr); wait on tr; end process;
  process begin add(sum(2), rj); wait on rj; end process;
  process begin add(sum(3), w); wait on w; end process;
  process begin add(sum(4), mix); wait on mix; end process;
  process begin add(sum(5), ct); wait on ct; end process;
  process begin add(sum(6), cr); wait on cr; end process;
  process begin add(sum(7), cw); wait on cw; end process;
  process begin add(sum(8), cc); wait on cc; end process;
  process begin add(sum(9), pd); wait on pd; end process;
  process begin add(sum(10), cz); wait on cz; end process;
  process begin add(sum(11), rd); wait on rd; end process;
  process begin add(sum(12), state_t'pos(s)); wait on s; end process;
  process begin add(sum(13), r.a); wait on r.a; end process;
  process begin add(sum(14), r.n); wait on r.n; end process;
  process begin add(sum(15), integer(rl * 8.0) mod 1000); wait on rl; end process;
  process begin add(sum(16), ii); wait on ii; end process;
  process begin add(sum(17), tm / 1 ns); wait on tm; end process;
  process begin add(sum(18), sl); wait on sl; end process;
end architecture;
