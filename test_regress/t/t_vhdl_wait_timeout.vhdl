-- DESCRIPTION: Verilator: VHDL waits with a timeout or on a part of a signal
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- wait with a timeout and wait on a part of a signal, under a pseudo-random input. The time and
-- the reason of every resumption give a checksum, whose value GHDL and NVC both compute.

library ieee;
use ieee.std_logic_1164.all;
use ieee.math_real.all;

entity t is end entity;

architecture sim of t is
  type rec_t is record
    a, b : std_logic;
  end record;
  type sums_t is array (0 to 13) of integer;
  signal x, y, c : std_logic := '0';
  signal v : std_logic_vector(3 downto 0) := "0000";
  signal r : rec_t := ('0', '0');
  signal i : integer := 0;
  signal rl : real := 0.0;
  signal sum : sums_t := (others => 0);
  signal stop : boolean := false;
  alias third : std_logic is v(2);

  procedure add(signal h : inout integer; b : boolean) is
    variable one : integer := 0;
  begin
    if b then
      one := 1;
    end if;
    if not stop then
      h <= (h * 31 + now / 1 ps + one) mod 1000003;
    end if;
  end procedure;
  function inv(a : std_logic) return std_logic is
  begin
    return not a;
  end function;
  procedure wait_high(signal s : in std_logic; constant limit : time; ok : out boolean) is
  begin
    wait until s = '1' for limit;
    ok := s = '1';
  end procedure;
begin
  c <= not c after 5 ns when now < 1 us;

  stimulus : process
    variable seed1 : positive := 3;
    variable seed2 : positive := 5;
    variable u : real;
  begin
    for k in 1 to 300 loop
      uniform(seed1, seed2, u);
      wait for integer(floor(u * 8.0)) * 1 ns;
      uniform(seed1, seed2, u);
      case integer(floor(u * 9.0)) is
        when 0 => x <= not x;
        when 1 => y <= not y;
        when 2 => v(0) <= not v(0);
        when 3 => v(1) <= not v(1);
        when 4 => v(2) <= not v(2);
        when 5 => r.a <= not r.a;
        when 6 => r.b <= not r.b;
        when 7 => i <= (i + 1) mod 3;
        when others => rl <= rl + 1.0;
      end case;
    end loop;
    wait for 100 ps;
    stop <= true;
    wait for 0 ns;
    assert sum = (353899, 226853, 984968, 27984, 379760, 728932, 243097, 6366, 676256, 232210, 412743, 946988, 769383, 161137) report "wrong resumptions" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;

  process begin wait until x = '1' for 10 ns; add(sum(0), x'event); end process;
  process begin wait on x, y for 7 ns; add(sum(1), y'event); end process;
  process begin wait on v(0), v(2); add(sum(2), v(2) = '1'); end process;
  process begin wait until v(0) = '1'; add(sum(3), true); end process;
  process begin wait until v(i) = '1'; add(sum(4), true); end process;
  process begin wait on r.b until r.a = '1' for 40 ns; add(sum(5), r.a = '1'); end process;
  process begin wait until rising_edge(c) for 8 ns; add(sum(6), c = '1'); wait for 1 ns; end process;
  process begin wait until rising_edge(c) and x = '1' for 100 ns; add(sum(7), c = '1'); end process;
  process begin wait until third = '1'; add(sum(8), true); end process;
  process begin wait until inv(r.b) = '1' for i * 5 ns; add(sum(9), r.b = '1'); wait for 3 ns; end process;
  process variable ok : boolean; begin
    wait_high(y, 11 ns, ok); add(sum(10), ok); wait for 1 ns;
  end process;
  process begin wait on rl for 20 ns; add(sum(11), rl > 10.0); end process;
  process begin wait on v(1 downto 0) until v(1 downto 0) = "11" for 0 ns;
    add(sum(12), v(0) = '1'); wait for 50 ns; end process;
  process begin wait on x until y = '1' for 13 ns; add(sum(13), x'event); end process;
end architecture;
