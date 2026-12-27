-- DESCRIPTION: Verilator: parameters that overlap each other or what the body uses, and the bounds of function results
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture sim of t is
  subtype u8 is unsigned(7 downto 0);
  type mem_t is array (0 to 7) of u8;
  type rec_t is record
    a : mem_t;
    i : integer range 0 to 7;
  end record;
  subtype high_t is std_logic_vector(15 downto 12);

  -- `s` is read after `t` is written
  procedure swap(s : in mem_t; t : inout mem_t; m, n : in integer) is
  begin
    t(m) := s(n);
    t(n) := s(m);
  end procedure;
  procedure add_twice(s : in u8; t : inout u8) is
  begin
    t := t + 1;
    if s(7) = '1' then
      return;
    end if;
    t := t + s;
  end procedure;
  procedure both(s, t : inout u8) is
  begin
    s := s + 1;
    t := t + 2;
    s := s + t;
  end procedure;
  procedure move(n : inout integer; t : inout u8; to_n : in integer) is
  begin
    n := to_n;
    t := t + n;
  end procedure;
  procedure defaults(o : out u8; k : in integer := 3) is
  begin
    if k = 3 then
      o := x"33";
    end if;
  end procedure;
  procedure nothing(o : out natural) is
  begin
  end procedure;
  function exchange(s : mem_t; n : integer) return mem_t is
    variable r : mem_t := s;
  begin
    r(n) := s(0);
    r(0) := s(n);
    return r;
  end function;
  function low(s : std_logic_vector) return integer is
  begin
    return s'low;
  end function;
  -- The result has the bounds of its subtype
  function high(s : std_logic_vector) return high_t is
  begin
    return s;
  end function;

  signal clk : std_logic := '0';
  signal x : unsigned(31 downto 0) := x"1234abcd";
begin
  process
  begin
    for n in 0 to 99 loop
      wait for 1 ns;
      clk <= '1';
      wait for 1 ns;
      clk <= '0';
      x <= resize(x * 69069 + 1, 32);
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;

  process (clk)
    variable v, w, c : mem_t := (others => x"00");
    variable r : rec_t := ((others => x"00"), 0);
    variable i, j, k : integer range 0 to 7 := 0;
    variable a, b, s1, s2 : u8 := x"00";
    variable p : integer range 0 to 15;

    procedure visible(t : inout u8) is
    begin
      t := t + 1;
      v(j) := t;
      t := t + v(i);
    end procedure;
    procedure index_changes(t : inout u8) is
    begin
      i := j;
      t := t + 1;
    end procedure;
    impure function count(s : u8) return u8 is
    begin
      b := b + 1;
      return s + b;
    end function;
    impure function window(n : integer) return std_logic_vector is
    begin
      p := p + n;
      return std_logic_vector(x(p + 3 downto p));
    end function;
    function join(s, t : std_logic_vector) return integer is
    begin
      return s'low * 16 + t'low;
    end function;
    constant h : std_logic_vector := high("1010");
  begin
    if rising_edge(clk) then
      i := to_integer(x(2 downto 0));
      j := to_integer(x(5 downto 3));
      a := x(15 downto 8);
      b := x(23 downto 16);
      for n in v'range loop
        v(n) := x(n + 7 downto n);
        w(n) := x(n + 15 downto n + 8);
      end loop;
      r := (w, i);

      -- Arrays as the same actual twice, apart, and as a part of a record. A simulator may pass them
      -- by reference, as GHDL does, but hun copies them where that differs.
      c := v;
      swap(v, v, i, j);
      assert v(i) = c(j) and v(j) = c(i) severity failure;
      swap(w, v, i, j);
      assert v(i) = w(j) and v(j) = w(i) severity failure;
      swap(r.a, r.a, i, j);
      assert r.a(i) = w(j) and r.a(j) = w(i) severity failure;
      c := v;
      v := exchange(v, i);
      assert v(i) = c(0) and v(0) = c(i) severity failure;

      -- Scalars, elements that may be the same one, and slices
      s1 := a;
      add_twice(a, a);
      if s1(7) = '1' then
        s2 := s1 + 1;
      else
        s2 := s1 + 1 + s1;
      end if;
      assert a = s2 severity failure;
      s1 := v(i);
      s2 := v(j);
      both(v(i), v(j));
      assert v(j) = s2 + 2 severity failure;
      assert i = j or v(i) = s1 + 1 + s2 + 2 severity failure;
      s1 := a;
      add_twice(resize(a(7 downto 4), 8), a);
      assert a = s1 + 1 + s1(7 downto 4) severity failure;

      -- The body uses the actual, or the index in it, by its own name
      s1 := v(i);
      visible(v(i));
      if i = j then
        assert v(i) = s1 + 1 + s1 + 1 severity failure;
      else
        assert v(i) = s1 + 1 + s1 and v(j) = s1 + 1 severity failure;
      end if;
      k := i;
      s1 := v(i);
      index_changes(v(i));
      assert i = j and v(k) = s1 + 1 severity failure;
      s1 := r.a(r.i);
      k := r.i;
      move(r.i, r.a(r.i), j);
      assert r.i = j and r.a(k) = s1 + j severity failure;
      s1 := b;
      a := count(b);
      assert a = s1 + s1 + 1 and b = s1 + 1 severity failure;

      -- A default as an actual, and an out parameter that is not assigned
      defaults(a);
      assert a = x"33" severity failure;
      p := 5;
      nothing(p);
      assert p = 0 severity failure;

      -- The bounds of a result are those at the time of its return
      p := i;
      assert join(window(1), window(2)) = (i + 1) * 16 + i + 3 severity failure;
      assert low(high(std_logic_vector(x(3 downto 0)))) = 12 severity failure;
      assert h'high = 15 and h(12) = '0' severity failure;
    end if;
  end process;
end architecture;
