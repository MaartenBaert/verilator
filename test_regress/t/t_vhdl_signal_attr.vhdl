-- DESCRIPTION: Verilator: VHDL attributes of the history of a signal
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The attributes that tell the history of a signal, under a pseudo-random input. What they give
-- in every process that reads them adds to a checksum, whose value GHDL and NVC both compute.

library ieee;
use ieee.std_logic_1164.all;

entity child is
  port (i : in std_logic; h : out integer);
end entity;

architecture rtl of child is
begin
  process
    variable sum : integer := 0;
  begin
    if now > 100 ns and i'delayed(1 ns) = '1' then
      sum := (sum * 31 + now / 1 ps + i'last_event / 1 ps) mod 1000003;
      h <= sum;
    end if;
    wait on i'delayed(1 ns);
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.math_real.all;

entity t is end entity;

architecture sim of t is
  type state_t is (s0, s1, s2);
  type rec_t is record
    a : std_logic;
    n : integer;
  end record;
  type sums_t is array (0 to 19) of integer;
  signal x, y, z, reg, clk : std_logic := '0';
  signal v : std_logic_vector(3 downto 0) := "0000";
  signal s : state_t := s0;
  signal r : rec_t := ('0', 1);
  signal rl : real := 0.0;
  signal stable0, stable5, mixed, quiet6, quiet0 : boolean := true;
  signal d0, d3 : std_logic := '0';
  signal ds : state_t := s0;
  signal sum : sums_t := (others => 0);
  signal stop : boolean := false;

  procedure add(signal h : inout integer; v : integer) is
  begin
    -- NVC starts S'delayed and S'last_value at 'U', whatever S starts at
    if now > 100 ns and not stop then
      h <= (h * 31 + now / 1 ps + v) mod 1000003;
    end if;
  end procedure;
  procedure add(signal h : inout integer; b : boolean) is
  begin
    if b then
      add(h, 1);
    else
      add(h, 0);
    end if;
  end procedure;
begin
  u : entity work.child port map (x, sum(0));
  clk <= not clk after 5 ns when now < 300 ns;

  stimulus : process
    variable seed1 : positive := 3;
    variable seed2 : positive := 5;
    variable u : real;
    variable k : integer;
  begin
    k := 0;
    while k < 300 loop
      k := k + 1;
      uniform(seed1, seed2, u);
      -- Half a nanosecond off, so no event is as old as a time that a process asks for
      wait for integer(floor(u * 8.0)) * 1 ns + 250 ps;
      uniform(seed1, seed2, u);
      case integer(floor(u * 10.0)) is
        when 0 => x <= not x;
        when 1 => x <= x;  -- A transaction without an event
        when 2 => y <= not y after 1 ns;
        when 3 => y <= '0', '0' after 4 ns;
        when 4 => v(0) <= not v(0);
        when 5 => v(1) <= not v(1);
        when 6 => v <= v;
        when 7 => if s = s2 then s <= s0; else s <= state_t'succ(s); end if;
        when 8 => r.a <= not r.a; r.n <= r.n + 1;
        when others => rl <= rl + 1.0;
      end case;
    end loop;
    wait for 100 ps;
    stop <= true;
    wait for 0 ns;
    assert sum = (278131, 669548, 598843, 51272, 58497, 755683, 397361, 225123, 803595, 788140, 450909, 660813, 992396, 733429, 88959, 614820, 972454, 373304, 352695, 68351) report "wrong values" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;

  register_p : process (clk)
  begin
    if rising_edge(clk) then
      reg <= x;
    end if;
  end process;

  -- The attributes that are signals
  stable0 <= x'stable;
  stable5 <= x'stable(5 ns);
  mixed <= not y'stable(3 ns) or v'stable(4 ns);
  quiet6 <= x'quiet(6 ns);
  quiet0 <= y'quiet;
  d0 <= x'delayed;
  d3 <= y'delayed(3 ns);
  ds <= s'delayed(2 ns);
  process begin add(sum(1), stable0); wait on stable0; end process;
  process begin add(sum(2), stable5); wait on stable5; end process;
  process begin add(sum(3), mixed); wait on mixed; end process;
  process begin add(sum(4), quiet6); wait on quiet6; end process;
  process begin add(sum(5), quiet0); wait on quiet0; end process;
  process begin add(sum(6), d0 = x); wait on d0; end process;
  process begin add(sum(7), d3 = '1'); wait on d3; end process;
  process begin add(sum(8), v'delayed(12 ns) = v); wait on v'delayed(12 ns); end process;
  process begin add(sum(9), state_t'pos(ds)); wait on ds; end process;

  -- As the condition and the sensitivity of a wait or a process
  process begin wait until x'stable(7 ns); add(sum(10), true); end process;
  process begin wait on v(1)'delayed(1 ns), x'delayed; add(sum(11), v(1) = '1'); end process;
  process begin wait on x until y'last_event > 3 ns for 50 ns; add(sum(12), y'last_event / 1 ps mod 1000); end process;
  process begin add(sum(13), x'active); wait on x'transaction; end process;
  process begin wait on y'transaction for 100 ns; add(sum(14), y'active); end process;
  process begin wait on v'transaction, reg'transaction; add(sum(15), v'active); end process;

  -- The ones that are functions
  process
    variable k : integer;
  begin
    wait for 5 ns;
    if now < 10 ns then
      wait for 100 ps;  -- From now on, never at the time of an event
    end if;
    if now > 200 ns then  -- Each signal has had an event
      k := (x'last_event / 1 ps + v(1)'last_event / 1 ps + r.n'last_event / 1 ps
            + v'last_event / 1 ps + v'last_active / 1 ps) mod 1000003;
      k := k * 2 + r.n'last_value + integer(rl'last_value) + state_t'pos(s'last_value);
      add(sum(16), k);
      add(sum(17), x'stable(4 ns));
    end if;
  end process;
  process
  begin
    if x'last_value = '1' and x'event then
      add(sum(18), y'last_value = '1');
    else
      add(sum(18), x'last_event / 1 ps mod 1000);
    end if;
    wait on x, y;
  end process;
  process begin add(sum(19), y'stable); wait on y, s; end process;
end architecture;
