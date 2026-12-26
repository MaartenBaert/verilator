-- DESCRIPTION: Verilator: conditional variable and signal assignments in subprograms and processes
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is end entity;

architecture rtl of t is
  type arr_t is array (0 to 1) of integer;
  function pick(x : boolean; a, b : integer) return integer is
    variable r : integer;
  begin
    r := a when x else b;
    return r;
  end function;
  function chain(n : integer) return integer is
    variable r : integer := 9;
  begin
    r := 10 when n = 0 else 20 when n = 1 else 30 when n = 2;
    return r;
  end function;
  function part(n : integer; v : std_logic_vector(7 downto 0)) return std_logic_vector is
    variable r : std_logic_vector(7 downto 0) := x"F0";
  begin
    for i in 0 to 3 loop
      r(i) := v(i) when i <= n else not v(i);
    end loop;
    return r;
  end function;
  function arr(x : boolean; n : integer) return integer is
    variable r : arr_t := (1, 2);
  begin
    r := (n, n + 1) when x else (others => 7);
    return r(0) * 100 + r(1);
  end function;
  procedure proc(x : boolean; signal s : out integer; variable y : inout integer) is
  begin
    s <= y when x else 5;
    y := y + 1 when x else 0 when y > 100;
  end procedure;
  signal c : boolean := false;
  signal n, o1, o2, o3, s, held : integer := 0;
  signal v, o4 : std_logic_vector(7 downto 0) := x"05";
begin
  o1 <= pick(c, n, n + 100);
  o2 <= chain(n);
  o3 <= arr(c, n);
  o4 <= part(n, v);
  process
    variable a, b, y : integer := 3;
  begin
    wait for 1 ns;
    assert o1 = 100 and o2 = 10 and o3 = 707 and o4 = x"FB" severity failure;
    c <= true;
    n <= 2;
    wait for 1 ns;
    assert o1 = 2 and o2 = 30 and o3 = 203 and o4 = x"FD" severity failure;
    n <= 3;
    wait for 1 ns;
    assert o2 = 9 severity failure;
    a := pick(c, n, 8) when c else 4;
    assert a = 3 severity failure;
    b := 5;
    (a, b) := arr_t'(b, a) when n = 3;
    a := a + 1 when not c;
    assert a = 5 and b = 3 severity failure;
    proc(c, s, y);
    wait for 1 ns;
    assert s = 3 and y = 4 severity failure;
    c <= false;
    y := 101;
    wait for 1 ns;
    proc(c, s, y);
    wait for 1 ns;
    assert s = 5 and y = 0 severity failure;
    -- Without an else, an earlier assignment of the same delta stays
    held <= 1;
    held <= 2 when c;
    wait for 1 ns;
    assert held = 1 severity failure;
    held <= 4;
    held <= unaffected when n = 3 else 6;
    wait for 1 ns;
    assert held = 4 severity failure;
    std.env.finish;
    wait;
  end process;
end architecture;
