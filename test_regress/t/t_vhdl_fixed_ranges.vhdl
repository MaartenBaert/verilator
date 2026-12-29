-- DESCRIPTION: Verilator: VHDL fixed-point values whose range does not contain the binary point
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use ieee.fixed_pkg.all;

entity t is
end entity;

architecture test of t is
  signal a : sfixed(3 downto -4) := "10110110";
  signal b : sfixed(1 downto -2) := "0110";
  signal c : ufixed(3 downto -4) := "10110110";
  signal d : ufixed(0 downto -3) := "0110";
  signal n : integer := 2;
  signal lo : sfixed(-3 downto -6) := "1011";
  signal lp : ufixed(-3 downto -6) := "1011";
  signal hi : ufixed(6 downto 3) := "1011";
  signal hs : sfixed(6 downto 3) := "1011";
  signal nl : sfixed(0 downto 1);
  constant k : sfixed := to_sfixed(-1.375, 2, -3);
  constant k2 : ufixed := to_ufixed(5, 4);
  constant k3 : sfixed := resize(k, 1, -1);
  type arr is array (0 to 2) of sfixed(2 downto -1);
  signal ar : arr := ("0101", "1011", "1110");
  type rec is record f : ufixed(1 downto -2); g : arr; end record;
  signal r : rec := ("1101", ("0001", "1001", "0111"));
  subtype sx is sfixed(4 downto -2);
  function id(x : sfixed) return sfixed is begin return x; end;
  function twice(x : sfixed) return sfixed is
    variable y : sfixed(x'high + 1 downto x'low);
  begin
    y := resize(x + x, y);
    return y;
  end;
  function sum(x : arr) return sfixed is
    variable y : sfixed(6 downto -1) := (others => '0');
  begin
    for i in x'range loop y := resize(y + x(i), y); end loop;
    return y;
  end;
  function lowbits(x : ufixed) return ufixed is begin return x(x'low + 1 downto x'low); end;
  function count(x : ufixed; y : natural) return ufixed is begin return x + y; end;
  signal go : std_logic := '0';

  procedure check(x : std_logic_vector; left, right, l, r, v : integer; what : string) is
  begin
    assert left = l and right = r
      report what & ": range " & integer'image(left) & " downto " & integer'image(right) severity failure;
    assert unsigned(x) = to_unsigned(v, x'length) or x'length = 0 report what & ": value" severity failure;
  end procedure;
  procedure ck(x : sfixed; l, r, v : integer; what : string) is
  begin
    check(to_slv(x), x'left, x'right, l, r, v, what);
  end procedure;
  procedure ck(x : ufixed; l, r, v : integer; what : string) is
  begin
    check(to_slv(x), x'left, x'right, l, r, v, what);
  end procedure;
  procedure ck(x : integer; v : integer; what : string) is
  begin
    assert x = v report what severity failure;
  end procedure;
  procedure ck(x, v : boolean; what : string) is
  begin
    assert x = v report what severity failure;
  end procedure;
begin
  go <= '1' after 1 ns;

  process (go) is
  begin
    if rising_edge(go) then
      ck(k, 2, -3, 53, "k");
      ck(k2, 4, 0, 5, "k2");
      ck(k3, 1, -1, 5, "k3");
      ck(id(a), 3, -4, 182, "id(a)");
      ck(id(a(1 downto -2)), 1, -2, 13, "id(a(1 downto -2))");
      ck(twice(b), 2, -2, 12, "twice(b)");
      ck(twice(twice(lo)), -1, -6, 44, "twice(twice(lo))");
      ck(sum(ar), 6, -1, 254, "sum(ar)");
      ck(sum(r.g), 6, -1, 1, "sum(r.g)");
      ck(r.f + d, 2, -3, 32, "r.f + d");
      ck(lowbits(c), -3, -4, 2, "lowbits(c)");
      ck(count(hi, 3), 7, 0, 91, "count(hi, 3)");
      ck(count(lp, 3), 0, 1, 0, "count(lp, 3)");
      ck(lo * hs, 4, -3, 25, "lo * hs");
      ck(lo + hs, 7, -6, 13819, "lo + hs");
      ck(hi - lp, 7, -6, 5621, "hi - lp");
      ck(-lo, -2, -6, 5, "-lo");
      ck(abs hs, 7, 3, 5, "abs hs");
      ck(abs nl, 0, 1, 0, "abs nl");
      ck(-nl, 0, 1, 0, "-nl");
      ck(nl + a, 0, 1, 0, "nl + a");
      ck(nl = a, false, "nl = a");
      ck(nl /= a, true, "nl /= a");
      ck(nl < a, false, "nl < a");
      ck(hi > 88, false, "hi > 88");
      ck(hi = 88, true, "hi = 88");
      ck(88 = hi, true, "88 = hi");
      ck(lp < 1, true, "lp < 1");
      ck(lp > 0, true, "lp > 0");
      ck(lo < 0, true, "lo < 0");
      ck(lo = -1, false, "lo = -1");
      ck(to_integer(lo), 0, "to_integer(lo)");
      ck(to_integer(hs), -40, "to_integer(hs)");
      ck(to_integer(nl), 0, "to_integer(nl)");
      ck(to_integer(lp), 0, "to_integer(lp)");
      ck(to_integer(sfixed'(b(-1 downto -2))), 0, "to_integer(sfixed'(b(-1 downto -2)))");
      ck(ar(1) + ar(2), 3, -1, 25, "ar(1) + ar(2)");
      ck(ar(n), 2, -1, 14, "ar(n)");
      ck(sx'(others => '1'), 4, -2, 127, "sx'(others => '1')");
      ck(resize(a, sx'high, sx'low), 4, -2, 110, "resize(a, sx'high, sx'low)");
      ck(resize(arg => a, left_index => 2, right_index => 0, overflow_style => ieee.fixed_float_types.fixed_wrap, round_style => ieee.fixed_float_types.fixed_truncate), 2, 0, 3, "resize(arg => a, left_index => 2, right_index => 0, overflow_style => ieee.fixed_float_types.fixed_wrap, round_style => ieee.fixed_float_types.fixed_truncate)");
      ck(resize(left_index => 2, right_index => 0, arg => a), 2, 0, 4, "resize(left_index => 2, right_index => 0, arg => a)");
      ck(to_ufixed(9, 2, -1, ieee.fixed_float_types.fixed_wrap), 2, -1, 2, "to_ufixed(9, 2, -1, ieee.fixed_float_types.fixed_wrap)");
      ck(to_ufixed(9, hi), 6, 3, 1, "to_ufixed(9, hi)");
      ck(to_ufixed(9, lp), -3, -6, 15, "to_ufixed(9, lp)");
      ck(to_sfixed(-9, 5), 5, 0, 55, "to_sfixed(-9, 5)");
      ck(to_sfixed(signed'("1011"), 5, 1), 5, 1, 30, "to_sfixed(signed'(""1011""), 5, 1)");
      ck(to_sfixed(signed'("1011")), 3, 0, 11, "to_sfixed(signed'(""1011""))");
      ck(to_sfixed(hi), 7, 3, 11, "to_sfixed(hi)");
      ck(to_sfixed(lp), -2, -6, 11, "to_sfixed(lp)");
      ck(a'low, -4, "a'low");
      ck(id(lo)'high, -3, "id(lo)'high");
      ck(integer'(k'length), 6, "integer'(k'length)");
      ck(maximum(a, 2), 3, -4, 32, "maximum(a, 2)");
      ck(minimum(2, a), 3, -4, 182, "minimum(2, a)");
      ck(maximum(a, 2.5), 3, -4, 40, "maximum(a, 2.5)");
      ck(maximum(lo, hs), 6, -6, 8187, "maximum(lo, hs)");
      ck(maximum(a, nl), 0, 1, 0, "maximum(a, nl)");
      ck(sfixed(c), 3, -4, 182, "sfixed(c)");
      ck(ufixed(a(1 downto -3)), 1, -3, 27, "ufixed(a(1 downto -3))");
      ck(hs - 1, 7, 0, 215, "hs - 1");
      ck(1 - lo, 0, 1, 0, "1 - lo");
      ck(lo * 3, 0, 1, 0, "lo * 3");
      ck(hs * 3, 13, 3, 2033, "hs * 3");
      ck(hs + 0.5, 7, 3, 27, "hs + 0.5");
      ck(hi + 1.5, 7, 3, 11, "hi + 1.5");
      ck(lo + 0.0625, -2, -6, 31, "lo + 0.0625");
      ck(find_leftmost(lp, '1'), -3, "find_leftmost(lp, '1')");
      ck(find_rightmost(hi, '0'), 5, "find_rightmost(hi, '0')");
      ck(std_match(b, a), false, "std_match(b, a)");
      ck(std_match(b, b), true, "std_match(b, b)");
      ck(shift_right(a, n), 3, -4, 237, "shift_right(a, n)");
      ck(shift_left(hs, 1), 6, 3, 6, "shift_left(hs, 1)");
      ck(to_01(a), 3, -4, 182, "to_01(a)");
      ck(to_sfixed(-1.375, a), 3, -4, 234, "to_sfixed(-1.375, a)");
      ck(resize(a, b), 1, -2, 8, "resize(a, b)");
      ck(resize(a, nl), 0, 1, 0, "resize(a, nl)");
      ck(sfixed'(a) + 1, 4, -4, 454, "sfixed'(a) + 1");
      ck(id(a) * id(b), 5, -6, 3652, "id(a) * id(b)");
      ck(id(to_sfixed(3, 4, 0)), 4, 0, 3, "id(to_sfixed(3, 4, 0))");
      report "*-* All Finished *-*";
      std.env.finish;
    end if;
  end process;
end architecture;
