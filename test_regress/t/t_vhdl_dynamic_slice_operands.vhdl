-- DESCRIPTION: Verilator: index ranges of operators and functions of slices at run-time positions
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

architecture test of t is
  type bools is array (natural range <>) of boolean;
  type pair is record
    a : bit_vector(7 downto 0);
  end record;

  -- The range and the value of an array
  function code(x : bit_vector) return integer is
    variable value : integer := 0;
  begin
    for i in x'range loop
      value := value * 2;
      if x(i) = '1' then
        value := value + 1;
      end if;
    end loop;
    return x'left * 10000 + x'right * 100 + value;
  end function;

  function code(x : unsigned) return integer is
  begin
    return x'left * 10000 + x'right * 100 + to_integer(x);
  end function;

  function code(x : bools) return integer is
    variable value : integer := 0;
  begin
    for i in x'range loop
      value := value * 2;
      if x(i) then
        value := value + 1;
      end if;
    end loop;
    return x'left * 10000 + x'right * 100 + value;
  end function;

  function clear_left(x : bit_vector) return bit_vector is
    variable r : bit_vector(x'range);
  begin
    r := x;
    r(r'left) := '0';
    return r;
  end function;

  -- The place of a slice stays when the variable in its bounds changes
  function later(x : bit_vector; start : integer) return integer is
    variable n : integer := start;
    constant c : bit_vector := not x(n + 3 downto n);
    variable v : bit_vector(c'range);
  begin
    n := n + 1;
    v := c;
    return code(v) + n * 1000000;
  end function;

  signal b : bit_vector(7 downto 0) := "10010110";
  signal u : unsigned(7 downto 0) := "10010110";
  signal o : bools(0 to 7) := (0 | 3 | 4 => true, others => false);
  signal p : pair := (a => "10010110");
  signal n : integer := 0;
begin
  process
    procedure check(got : integer; expected : integer; name : string) is
    begin
      assert got = expected
        report "Wrong " & name & ": " & integer'image(got) & ", not " & integer'image(expected)
        severity failure;
    end procedure;
  begin
    n <= 2;
    wait for 1 ns;
    check(code(b(n + 3 downto n)), 50205, "slice");
    check(code(not b(n + 3 downto n)), 50210, "not");
    check(code(not p.a(n + 3 downto n)), 50210, "not of a field");
    check(code(b(n + 3 downto n) and b(3 downto 0)), 50204, "and");
    check(code(b(n + 3 downto n) and '1'), 50205, "and with an element");
    check(code('1' xor b(n + 3 downto n)), 50210, "xor with an element");
    check(code(b(n + 3 downto n) sll 1), 50210, "sll");
    check(code(b(n + 3 downto n) rol 1), 50210, "rol");
    check(code(clear_left(not b(n + 3 downto n))), 50202, "function of not");
    check(code(clear_left(clear_left(not b(n + 3 downto n)) sll 1)), 50204, "nested functions");
    check(code(b(7 downto 4)(n + 4 downto n + 3)), 60500, "slice of a slice");
    check(code(u(n + 3 downto n)), 50205, "unsigned slice");
    check(code(shift_right(u(n + 3 downto n), 1)), 30002, "shift_right");
    check(code(u(n + 3 downto n) + 1), 30006, "sum");
    check(code(not o(n to n + 3)), 20509, "not, ascending");
    check(code(o(n to n + 3) or o(0 to 3)), 20515, "or, ascending");
    check(later(b, n), 3050210, "constant from a slice");
    check(to_integer(signed'(3 => u(7), 2 downto 0 => '0')), 1, "range in a choice of an actual");
    n <= 4;
    wait for 1 ns;
    check(code(not b(n + 3 downto n)), 70406, "not, elsewhere");
    check(code(not o(n to n + 3)), 40707, "not, ascending, elsewhere");
    check(later(b, n), 5070406, "constant, elsewhere");
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
