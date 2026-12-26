-- DESCRIPTION: Verilator: VHDL types declared by a range, and values that take their type from the context
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package my_types is
  type count_t is range 0 to 9;
  constant c_two : count_t := 2;
  constant c_three : count_t := c_two + 1;
  function plain(c : count_t) return integer;
  -- One name for two types, which a call tells apart
  function kind(c : count_t) return string;
  function kind(n : integer) return string;
end package;

package body my_types is
  function plain(c : count_t) return integer is
  begin
    return integer(c);
  end function;
  function kind(c : count_t) return string is
  begin
    return "count";
  end function;
  function kind(n : integer) return string is
  begin
    return "other";
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use work.my_types.all;

entity adder is
  generic (N : count_t := 1);
  port (a : in count_t; q : out count_t);
end entity;

architecture rtl of adder is
begin
  q <= a + N;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use ieee.math_real.all;
use work.my_types.all;

entity t is
end entity;

architecture sim of t is
  subtype low_t is count_t range 1 to 3;
  type gain_t is range 0.0 to 100.0;
  constant c_low : real := -1.5;
  type level_t is range c_low to 4.0;
  type tab_t is array (count_t) of integer;
  type rec_t is record
    c : count_t;
    n : integer;
  end record;
  type point_t is record
    n : integer;
  end record;
  constant c_gain : gain_t := 2.5;
  constant c_mod : real := 5.5 mod 2.0;  -- Declared by ieee.math_real
  constant c_left : time := 5 ns mod 2 ns;
  signal a, q : count_t := 4;
  signal g : gain_t := 1.5;

  function first_bit(v : bit_vector := "10") return bit is
  begin
    return v(v'left);
  end function;
  function "<"(l, r : point_t) return boolean is
  begin
    return l.n < r.n;
  end function;
  function "?="(l, r : integer) return std_logic is
  begin
    if l = r then
      return '1';
    end if;
    return '0';
  end function;
  function "*"(l, r : time) return integer is
  begin
    return (l / 1 ns) * (r / 1 ns);
  end function;
begin
  u_adder : entity work.adder generic map (N => c_two) port map (a => a, q => q);

  process
    variable c : count_t := 0;
    variable l : low_t;
    variable t : tab_t;
    variable r : rec_t;
    variable p1, p2 : point_t;
    variable n : integer;
    variable ok : boolean;
    variable s : string(1 to 6);
  begin
    wait for c_left;  -- 1 ns
    assert now = 1 ns report "mod of a time" severity failure;
    assert q = 6 report "port of a declared integer type" severity failure;
    assert c_three = 3 and plain(c_three) = 3 severity failure;
    assert kind(a) = "count" and kind(plain(a)) = "other" report "overload" severity failure;
    l := 3;
    c := 2 * l - 1;
    assert c = 5 severity failure;
    c := (c + 4) mod 7;
    assert c = 2 severity failure;
    c := count_t(plain(c) * 3) + count_t(2.4);
    assert c = 8 and count_t'pos(c) = 8 severity failure;
    for k in count_t loop
      t(k) := count_t'pos(k) * 2;
      c := k;
    end loop;
    assert t(l) = 6 and t(count_t'high) = 18 and c = count_t'high severity failure;
    c := low_t'low;
    for k in c to l loop
      n := t(k);
    end loop;
    assert n = 6 severity failure;
    r := (c => l, n => plain(l) + 1);
    assert r.c = 3 and r.n = 4 severity failure;
    case r.c is
      when 0 to 2 => ok := false;
      when c_three => ok := true;
      when others => ok := false;
    end case;
    assert ok report "case of a declared integer type" severity failure;
    assert real(g * 2.0 + c_gain) = 5.5 report "declared real type" severity failure;
    assert level_t'left = -1.5 and real(level_t'high) = 4.0 and level_t'low = level_t(c_low)
      report "bounds of a declared real type" severity failure;
    assert c_mod = 1.5 report "mod of a real" severity failure;
    assert bit'pos(first_bit) = 1 report "literal default" severity failure;
    -- An array of the aggregate's own type gives several elements
    s := ("ab", "01", others => 'x');
    assert s = "ab01xx" report "strings in a string aggregate" severity failure;
    s := (2 to 4 => "cde", others => '-');
    assert s = "-cde--" report "string for a range of elements" severity failure;
    p1 := (n => 1);
    p2 := (n => 2);
    assert p1 < p2 and not (p2 < p1) report "declared ordering" severity failure;
    assert (n ?= 6) = '1' report "declared matching equality" severity failure;
    n := 3 ns * 2 ns;
    assert n = 6 report "declared product of times" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
