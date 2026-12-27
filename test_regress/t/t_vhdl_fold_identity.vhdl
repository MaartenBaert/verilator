-- DESCRIPTION: Verilator: which operation a static expression is: one of a library or of the design, and on reals
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package fold_identity_gpkg is
  generic (ratio : real := 1.0);
  constant C : integer := integer(ratio * 2.4);
  function scale(i : integer) return integer;
end package;

package body fold_identity_gpkg is
  function scale(i : integer) return integer is begin return integer(real(i) * ratio / 5.0); end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use ieee.math_real.all;

entity t is end entity;

architecture rtl of t is
  package whole is new work.fold_identity_gpkg generic map (ratio => 2.0);
  package fraction is new work.fold_identity_gpkg generic map (ratio => 1.6);
  constant X : std_logic_vector(31 downto 0) := x"9D2C5680";
  constant R07 : real := 0.7;

  procedure check(name : string; got, expected : integer) is
  begin
    assert got = expected
      report name & ": " & integer'image(got) & " instead of " & integer'image(expected) severity failure;
  end procedure;

  -- Functions of the design with the names of others
  function max(l, r : integer) return integer is begin if l > r then return r; end if; return l; end function;
  function min(l, r : integer) return integer is begin if l > r then return l; end if; return r; end function;
  function floor(r : real) return integer is variable i : integer; begin i := integer(r) + 3; return i; end function;
  function sqrt(r : real) return real is variable v : real; begin v := r + 1.0; return v; end function;
  function log2(n : natural) return natural is
    variable r : natural := 0;
  begin
    while 2 ** r < n loop r := r + 1; end loop;
    return r + 10;
  end function;

  -- Reals as actuals, constants and operands
  function tenths(r : real) return integer is begin return integer(r * 10.0); end function;
  function more(r : real) return integer is constant c : real := r + 0.4; begin return integer(c * 10.0); end function;
  function in_ns(t : time) return integer is begin return t / 1 ns; end function;

  function low_of(s : string; n : integer) return integer is
    constant c : string := s(n + 1 to n + 2);
  begin return c'low; end function;
  function low_converted(s : string; n : integer) return integer is
    constant c : string := string(s(n + 1 to n + 2));
  begin return c'low; end function;
begin
  process
    variable a, n, p, q, v : integer;
    variable u : unsigned(2 downto 0);
    function by_default(i : integer := v) return integer is begin return i; end function;
    function by_body(i : integer) return integer is begin return by_default + i; end function;
  begin
    check("max", max(5, 3), 3);
    check("min", min(5, 3), 5);
    check("floor", floor(2.0), 5);
    check("sqrt", integer(sqrt(4.0)), 5);
    check("log2 of the design", log2(8), 13);
    check("log2 of the library", integer(log2(8.0)), 3);
    check("log2 of a conversion", natural(ceil(log2(real(9)))), 4);
    check("generic", whole.scale(8) + whole.C, 8);
    check("fractional generic", fraction.scale(8) + fraction.C, 7);
    check("scaled time", in_ns((0.7 + 0.1) * 10 ns), 8);
    check("divided time", in_ns(8 ns / (0.7 + 0.1)), 10);

    -- The width of a slice follows from such values
    p := tenths(0.7 + 0.1); check("slice sum", to_integer(unsigned(X(p + 7 downto 7))), 173);
    p := tenths(R07 + 0.1); check("slice constant", to_integer(unsigned(X(p + 7 downto 7))), 173);
    p := more(0.7 + 0.1); check("slice local constant", to_integer(unsigned(X(p + 1 downto 7))), 45);
    p := 5 when 0.7 + 0.1 < 0.9 else 1; check("slice relation", to_integer(unsigned(X(p + 7 downto 7))), 45);
    p := in_ns((0.7 + 0.1) * 10 ns); check("slice time", to_integer(unsigned(X(p + 7 downto 7))), 173);

    -- Whatever is computed from constants is one, also if they were assigned to a variable
    a := 3; a := a * 4 + 4;
    p := log2(a) / 2; check("slice function", to_integer(unsigned(X(p + 1 downto 0))), 128);
    p := abs (1 - a) mod 8; check("slice operators", to_integer(unsigned(X(p + 7 downto 7))), 173);
    q := to_integer(unsigned(X(9 downto 8)));
    check("slice at a variable", to_integer(unsigned(X(q + log2(a) - 7 downto q))), 160);

    -- Any function may stand in both bounds of a slice
    for i in 0 to 5 loop
      u := to_unsigned(i, 3);
      n := to_integer(unsigned(X(maximum(i, 3) + 3 downto maximum(i, 3))))
           + 16 * to_integer(unsigned(X(to_integer(u & '1') + 3 downto to_integer(u & '1'))))
           + 256 * to_integer(unsigned(X(to_integer(shift_left(u, 1)) + 3 downto to_integer(shift_left(u, 1)))))
           + 4096 * to_integer(unsigned(X(integer(ceil(real(i) / 2.0)) + 3 downto integer(ceil(real(i) / 2.0)))));
      p := 0;
      for j in 0 to 3 loop
        if X(maximum(i, 3) + j) = '1' then p := p + 2 ** j; end if;
        if X(2 * i + 1 + j) = '1' then p := p + 2 ** (j + 4); end if;
        if X((2 * i) mod 8 + j) = '1' then p := p + 2 ** (j + 8); end if;
        if X((i + 1) / 2 + j) = '1' then p := p + 2 ** (j + 12); end if;
      end loop;
      check("slice of a function", n, p);
    end loop;

    -- A constant takes the bounds of its value, a string like any other array
    check("string constant", low_of("abcdefgh", 3), 4);
    check("converted string", low_converted("abcdefgh", 3), 4);

    -- A function whose result depends on a default differs from one call to the next
    v := 1; q := by_default; v := 2; p := by_default;
    check("default", p - q, 1);
    v := 1; q := by_body(0); v := 2; p := by_body(0);
    check("default in a body", p - q, 1);

    a := 9;
    for i in 1 to 2 loop
      p := std.standard."mod"(a, 4); q := std.standard."mod"(a, 4);
      check("slice predefined", to_integer(unsigned(X(p + 9 downto q + 7))), 9 - 3 * i);
      a := a + 1;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
