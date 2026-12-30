-- DESCRIPTION: Verilator: VHDL vectors of any width next to an integer
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- An operation of a signed or unsigned with an integer gives the same as one with that number as a
-- vector: for a literal, for a constant and for an integer that is only known at run time, during
-- elaboration and at run time. The functions return the number of the first check that fails.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity check_signed is
  generic (W : positive; K : integer);
end;

architecture test of check_signed is
  constant N : positive := W + 33;  -- Enough for each result
  subtype num is signed(W - 1 downto 0);
  subtype wide is signed(N - 1 downto 0);
  type nums is array (natural range <>) of num;
  function of_constant(a : num) return natural is
    constant v : num := to_signed(K, W);
    constant x : wide := resize(a, N);
    constant y : wide := to_signed(K, N);
    constant lowest : num := shift_left(to_signed(1, W), W - 1);
  begin
    if not (a + K = a + v and K + a = v + a and a - K = a - v and K - a = v - a) then
      return 1;
    end if;
    if not (a * K = a * v and K * a = v * a) then
      return 2;
    end if;
    if not ((a = K) = (x = y) and (a /= K) = (x /= y) and (a < K) = (x < y)
        and (a <= K) = (x <= y)) then
      return 3;
    end if;
    if not ((a > K) = (x > y) and (a >= K) = (x >= y)) then
      return 4;
    end if;
    if not ((K = a) = (y = x) and (K /= a) = (y /= x) and (K < a) = (y < x)
        and (K <= a) = (y <= x)) then
      return 5;
    end if;
    if not ((K > a) = (y > x) and (K >= a) = (y >= x)) then
      return 6;
    end if;
    if not (minimum(a, K) = minimum(a, v) and maximum(a, K) = maximum(a, v)) then
      return 7;
    end if;
    if not (minimum(K, a) = minimum(v, a) and maximum(K, a) = maximum(v, a)) then
      return 8;
    end if;
    if not ((a ?= K) = (a ?= v) and (a ?/= K) = (a ?/= v) and (a ?< K) = (a ?< v)
        and (a ?<= K) = (a ?<= v)) then
      return 9;
    end if;
    if not ((a ?> K) = (a ?> v) and (a ?>= K) = (a ?>= v) and (K ?= a) = (v ?= a)
        and (K ?< a) = (v ?< a)) then
      return 10;
    end if;
    if not (resize(to_signed(K, 32), W) = resize(to_signed(K, N), W)) then
      return 11;
    end if;
    if y /= 0 and not (y = -1 and a = lowest) then
      if not (resize(a / K, N) = resize(resize(x / y, W), N)) then
        return 12;
      end if;
      if not (a mod K = resize(x mod y, W)) then
        return 13;
      end if;
      if not (a rem K = resize(x rem y, W)) then
        return 14;
      end if;
    end if;
    if x /= 0 and not (x = -1 and y = resize(to_signed(-2147483648, 32), N)) then
      if not (K / a = resize(y / x, W)) then
        return 15;
      end if;
      if not (K mod a = resize(y mod x, W)) then
        return 16;
      end if;
      if not (K rem a = resize(y rem x, W)) then
        return 17;
      end if;
    end if;
    return 0;
  end;
  function of_integer(a : num; i : integer) return natural is
    constant v : num := to_signed(i, W);
    constant x : wide := resize(a, N);
    constant y : wide := to_signed(i, N);
    constant lowest : num := shift_left(to_signed(1, W), W - 1);
  begin
    if not (a + i = a + v and i + a = v + a and a - i = a - v and i - a = v - a) then
      return 1;
    end if;
    if not (a * i = a * v and i * a = v * a) then
      return 2;
    end if;
    if not ((a = i) = (x = y) and (a /= i) = (x /= y) and (a < i) = (x < y)
        and (a <= i) = (x <= y)) then
      return 3;
    end if;
    if not ((a > i) = (x > y) and (a >= i) = (x >= y)) then
      return 4;
    end if;
    if not ((i = a) = (y = x) and (i /= a) = (y /= x) and (i < a) = (y < x)
        and (i <= a) = (y <= x)) then
      return 5;
    end if;
    if not ((i > a) = (y > x) and (i >= a) = (y >= x)) then
      return 6;
    end if;
    if not (minimum(a, i) = minimum(a, v) and maximum(a, i) = maximum(a, v)) then
      return 7;
    end if;
    if not (minimum(i, a) = minimum(v, a) and maximum(i, a) = maximum(v, a)) then
      return 8;
    end if;
    if not ((a ?= i) = (a ?= v) and (a ?/= i) = (a ?/= v) and (a ?< i) = (a ?< v)
        and (a ?<= i) = (a ?<= v)) then
      return 9;
    end if;
    if not ((a ?> i) = (a ?> v) and (a ?>= i) = (a ?>= v) and (i ?= a) = (v ?= a)
        and (i ?< a) = (v ?< a)) then
      return 10;
    end if;
    if not (resize(to_signed(i, 32), W) = resize(to_signed(i, N), W)) then
      return 11;
    end if;
    if y /= 0 and not (y = -1 and a = lowest) then
      if not (resize(a / i, N) = resize(resize(x / y, W), N)) then
        return 12;
      end if;
      if not (a mod i = resize(x mod y, W)) then
        return 13;
      end if;
      if not (a rem i = resize(x rem y, W)) then
        return 14;
      end if;
    end if;
    if x /= 0 and not (x = -1 and y = resize(to_signed(-2147483648, 32), N)) then
      if not (i / a = resize(y / x, W)) then
        return 15;
      end if;
      if not (i mod a = resize(y mod x, W)) then
        return 16;
      end if;
      if not (i rem a = resize(y rem x, W)) then
        return 17;
      end if;
    end if;
    return 0;
  end;
  function of_literal(a : num) return natural is
    constant v : num := to_signed((-3), W);
    constant x : wide := resize(a, N);
    constant y : wide := to_signed((-3), N);
    constant lowest : num := shift_left(to_signed(1, W), W - 1);
  begin
    if not (a + (-3) = a + v and (-3) + a = v + a and a - (-3) = a - v and (-3) - a = v - a) then
      return 1;
    end if;
    if not (a * (-3) = a * v and (-3) * a = v * a) then
      return 2;
    end if;
    if not ((a = (-3)) = (x = y) and (a /= (-3)) = (x /= y) and (a < (-3)) = (x < y)
        and (a <= (-3)) = (x <= y)) then
      return 3;
    end if;
    if not ((a > (-3)) = (x > y) and (a >= (-3)) = (x >= y)) then
      return 4;
    end if;
    if not (((-3) = a) = (y = x) and ((-3) /= a) = (y /= x) and ((-3) < a) = (y < x)
        and ((-3) <= a) = (y <= x)) then
      return 5;
    end if;
    if not (((-3) > a) = (y > x) and ((-3) >= a) = (y >= x)) then
      return 6;
    end if;
    if not (minimum(a, (-3)) = minimum(a, v) and maximum(a, (-3)) = maximum(a, v)) then
      return 7;
    end if;
    if not (minimum((-3), a) = minimum(v, a) and maximum((-3), a) = maximum(v, a)) then
      return 8;
    end if;
    if not ((a ?= (-3)) = (a ?= v) and (a ?/= (-3)) = (a ?/= v) and (a ?< (-3)) = (a ?< v)
        and (a ?<= (-3)) = (a ?<= v)) then
      return 9;
    end if;
    if not ((a ?> (-3)) = (a ?> v) and (a ?>= (-3)) = (a ?>= v) and ((-3) ?= a) = (v ?= a)
        and ((-3) ?< a) = (v ?< a)) then
      return 10;
    end if;
    if not (resize(to_signed((-3), 32), W) = resize(to_signed((-3), N), W)) then
      return 11;
    end if;
    if not (y = -1 and a = lowest) then
      if not (resize(a / (-3), N) = resize(resize(x / y, W), N)) then
        return 12;
      end if;
      if not (a mod (-3) = resize(x mod y, W)) then
        return 13;
      end if;
      if not (a rem (-3) = resize(x rem y, W)) then
        return 14;
      end if;
    end if;
    if x /= 0 and not (x = -1 and y = resize(to_signed(-2147483648, 32), N)) then
      if not ((-3) / a = resize(y / x, W)) then
        return 15;
      end if;
      if not ((-3) mod a = resize(y mod x, W)) then
        return 16;
      end if;
      if not ((-3) rem a = resize(y rem x, W)) then
        return 17;
      end if;
    end if;
    return 0;
  end;
  constant VALUES : nums := (
    to_signed(7, W),
    to_signed(-5, W),
    to_signed(-3, W),
    to_signed(-1, W),
    to_signed(0, W),
    shift_left(to_signed(1, W), W - 1),
    not shift_left(to_signed(1, W), W - 1),
    to_signed(2147483647, W),
    to_signed(-2147483648, W),
    shift_left(to_signed(1, W), W - 2));
  function all_of return natural is
  begin
    for j in VALUES'range loop
      if of_constant(VALUES(j)) /= 0 then
        return 100 + 10000 * j + of_constant(VALUES(j));
      end if;
      if of_literal(VALUES(j)) /= 0 then
        return 200 + 10000 * j + of_literal(VALUES(j));
      end if;
      if of_integer(VALUES(j), K) /= 0 then
        return 300 + 10000 * j + of_integer(VALUES(j), K);
      end if;
    end loop;
    return 0;
  end;
  constant ELABORATED : natural := all_of;
  type integers is array (natural range <>) of integer;
  constant NUMBERS : integers := (K, -2147483648, -3, -1, 0, 3, 2147483647);
  signal number : integer := K;
  signal a : num := VALUES(0);
begin
  process
  begin
    assert ELABORATED = 0
      report "signed " & integer'image(W) & " " & integer'image(K) & ": "
             & integer'image(ELABORATED)
      severity failure;
    for j in VALUES'range loop
      a <= VALUES(j);
      wait for 1 ns;
      assert of_constant(a) = 0
        report "signed of_constant " & integer'image(W) & " " & integer'image(K) & " "
               & integer'image(j)
        severity failure;
      assert of_literal(a) = 0
        report "signed of_literal " & integer'image(W) & " " & integer'image(K) & " "
               & integer'image(j)
        severity failure;
      for l in NUMBERS'range loop
        number <= NUMBERS(l);
        wait for 1 ns;
        assert of_integer(a, number) = 0
          report "signed of_integer " & integer'image(W) & " " & integer'image(NUMBERS(l)) & " "
                 & integer'image(j)
          severity failure;
      end loop;
    end loop;
    wait;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity check_unsigned is
  generic (W : positive; K : natural);
end;

architecture test of check_unsigned is
  constant N : positive := W + 33;  -- Enough for each result
  subtype num is unsigned(W - 1 downto 0);
  subtype wide is unsigned(N - 1 downto 0);
  type nums is array (natural range <>) of num;
  function of_constant(a : num) return natural is
    constant v : num := to_unsigned(K, W);
    constant x : wide := resize(a, N);
    constant y : wide := to_unsigned(K, N);
  begin
    if not (a + K = a + v and K + a = v + a and a - K = a - v and K - a = v - a) then
      return 1;
    end if;
    if not (a * K = a * v and K * a = v * a) then
      return 2;
    end if;
    if not ((a = K) = (x = y) and (a /= K) = (x /= y) and (a < K) = (x < y)
        and (a <= K) = (x <= y)) then
      return 3;
    end if;
    if not ((a > K) = (x > y) and (a >= K) = (x >= y)) then
      return 4;
    end if;
    if not ((K = a) = (y = x) and (K /= a) = (y /= x) and (K < a) = (y < x)
        and (K <= a) = (y <= x)) then
      return 5;
    end if;
    if not ((K > a) = (y > x) and (K >= a) = (y >= x)) then
      return 6;
    end if;
    if not (minimum(a, K) = minimum(a, v) and maximum(a, K) = maximum(a, v)) then
      return 7;
    end if;
    if not (minimum(K, a) = minimum(v, a) and maximum(K, a) = maximum(v, a)) then
      return 8;
    end if;
    if not ((a ?= K) = (a ?= v) and (a ?/= K) = (a ?/= v) and (a ?< K) = (a ?< v)
        and (a ?<= K) = (a ?<= v)) then
      return 9;
    end if;
    if not ((a ?> K) = (a ?> v) and (a ?>= K) = (a ?>= v) and (K ?= a) = (v ?= a)
        and (K ?< a) = (v ?< a)) then
      return 10;
    end if;
    if not (resize(to_unsigned(K, 31), W) = v) then
      return 11;
    end if;
    if y /= 0 then
      if not (resize(a / K, N) = resize(resize(x / y, W), N)) then
        return 12;
      end if;
      if not (a mod K = resize(x mod y, W)) then
        return 13;
      end if;
      if not (a rem K = resize(x rem y, W)) then
        return 14;
      end if;
    end if;
    if x /= 0 then
      if not (K / a = resize(y / x, W)) then
        return 15;
      end if;
      if not (K mod a = resize(y mod x, W)) then
        return 16;
      end if;
      if not (K rem a = resize(y rem x, W)) then
        return 17;
      end if;
    end if;
    return 0;
  end;
  function of_integer(a : num; i : natural) return natural is
    constant v : num := to_unsigned(i, W);
    constant x : wide := resize(a, N);
    constant y : wide := to_unsigned(i, N);
  begin
    if not (a + i = a + v and i + a = v + a and a - i = a - v and i - a = v - a) then
      return 1;
    end if;
    if not (a * i = a * v and i * a = v * a) then
      return 2;
    end if;
    if not ((a = i) = (x = y) and (a /= i) = (x /= y) and (a < i) = (x < y)
        and (a <= i) = (x <= y)) then
      return 3;
    end if;
    if not ((a > i) = (x > y) and (a >= i) = (x >= y)) then
      return 4;
    end if;
    if not ((i = a) = (y = x) and (i /= a) = (y /= x) and (i < a) = (y < x)
        and (i <= a) = (y <= x)) then
      return 5;
    end if;
    if not ((i > a) = (y > x) and (i >= a) = (y >= x)) then
      return 6;
    end if;
    if not (minimum(a, i) = minimum(a, v) and maximum(a, i) = maximum(a, v)) then
      return 7;
    end if;
    if not (minimum(i, a) = minimum(v, a) and maximum(i, a) = maximum(v, a)) then
      return 8;
    end if;
    if not ((a ?= i) = (a ?= v) and (a ?/= i) = (a ?/= v) and (a ?< i) = (a ?< v)
        and (a ?<= i) = (a ?<= v)) then
      return 9;
    end if;
    if not ((a ?> i) = (a ?> v) and (a ?>= i) = (a ?>= v) and (i ?= a) = (v ?= a)
        and (i ?< a) = (v ?< a)) then
      return 10;
    end if;
    if not (resize(to_unsigned(i, 31), W) = v) then
      return 11;
    end if;
    if y /= 0 then
      if not (resize(a / i, N) = resize(resize(x / y, W), N)) then
        return 12;
      end if;
      if not (a mod i = resize(x mod y, W)) then
        return 13;
      end if;
      if not (a rem i = resize(x rem y, W)) then
        return 14;
      end if;
    end if;
    if x /= 0 then
      if not (i / a = resize(y / x, W)) then
        return 15;
      end if;
      if not (i mod a = resize(y mod x, W)) then
        return 16;
      end if;
      if not (i rem a = resize(y rem x, W)) then
        return 17;
      end if;
    end if;
    return 0;
  end;
  function of_literal(a : num) return natural is
    constant v : num := to_unsigned(2147483647, W);
    constant x : wide := resize(a, N);
    constant y : wide := to_unsigned(2147483647, N);
  begin
    if not (a + 2147483647 = a + v and 2147483647 + a = v + a and a - 2147483647 = a - v
        and 2147483647 - a = v - a) then
      return 1;
    end if;
    if not (a * 2147483647 = a * v and 2147483647 * a = v * a) then
      return 2;
    end if;
    if not ((a = 2147483647) = (x = y) and (a /= 2147483647) = (x /= y)
        and (a < 2147483647) = (x < y) and (a <= 2147483647) = (x <= y)) then
      return 3;
    end if;
    if not ((a > 2147483647) = (x > y) and (a >= 2147483647) = (x >= y)) then
      return 4;
    end if;
    if not ((2147483647 = a) = (y = x) and (2147483647 /= a) = (y /= x)
        and (2147483647 < a) = (y < x) and (2147483647 <= a) = (y <= x)) then
      return 5;
    end if;
    if not ((2147483647 > a) = (y > x) and (2147483647 >= a) = (y >= x)) then
      return 6;
    end if;
    if not (minimum(a, 2147483647) = minimum(a, v)
        and maximum(a, 2147483647) = maximum(a, v)) then
      return 7;
    end if;
    if not (minimum(2147483647, a) = minimum(v, a)
        and maximum(2147483647, a) = maximum(v, a)) then
      return 8;
    end if;
    if not ((a ?= 2147483647) = (a ?= v) and (a ?/= 2147483647) = (a ?/= v)
        and (a ?< 2147483647) = (a ?< v) and (a ?<= 2147483647) = (a ?<= v)) then
      return 9;
    end if;
    if not ((a ?> 2147483647) = (a ?> v) and (a ?>= 2147483647) = (a ?>= v)
        and (2147483647 ?= a) = (v ?= a) and (2147483647 ?< a) = (v ?< a)) then
      return 10;
    end if;
    if not (resize(to_unsigned(2147483647, 31), W) = v) then
      return 11;
    end if;
    if x >= 0 then
      if not (resize(a / 2147483647, N) = resize(resize(x / y, W), N)) then
        return 12;
      end if;
      if not (a mod 2147483647 = resize(x mod y, W)) then
        return 13;
      end if;
      if not (a rem 2147483647 = resize(x rem y, W)) then
        return 14;
      end if;
    end if;
    if x /= 0 then
      if not (2147483647 / a = resize(y / x, W)) then
        return 15;
      end if;
      if not (2147483647 mod a = resize(y mod x, W)) then
        return 16;
      end if;
      if not (2147483647 rem a = resize(y rem x, W)) then
        return 17;
      end if;
    end if;
    return 0;
  end;
  constant VALUES : nums := (
    to_unsigned(7, W),
    to_unsigned(3, W),
    to_unsigned(0, W),
    not to_unsigned(0, W),
    shift_left(to_unsigned(1, W), W - 1),
    to_unsigned(2147483647, W),
    not shift_left(to_unsigned(1, W), W - 1));
  function all_of return natural is
  begin
    for j in VALUES'range loop
      if of_constant(VALUES(j)) /= 0 then
        return 100 + 10000 * j + of_constant(VALUES(j));
      end if;
      if of_literal(VALUES(j)) /= 0 then
        return 200 + 10000 * j + of_literal(VALUES(j));
      end if;
      if of_integer(VALUES(j), K) /= 0 then
        return 300 + 10000 * j + of_integer(VALUES(j), K);
      end if;
    end loop;
    return 0;
  end;
  constant ELABORATED : natural := all_of;
  type integers is array (natural range <>) of integer;
  constant NUMBERS : integers := (K, 0, 1, 3, 2147483647);
  signal number : natural := K;
  signal a : num := VALUES(0);
begin
  process
  begin
    assert ELABORATED = 0
      report "unsigned " & integer'image(W) & " " & integer'image(K) & ": "
             & integer'image(ELABORATED)
      severity failure;
    for j in VALUES'range loop
      a <= VALUES(j);
      wait for 1 ns;
      assert of_constant(a) = 0
        report "unsigned of_constant " & integer'image(W) & " " & integer'image(K) & " "
               & integer'image(j)
        severity failure;
      assert of_literal(a) = 0
        report "unsigned of_literal " & integer'image(W) & " " & integer'image(K) & " "
               & integer'image(j)
        severity failure;
      for l in NUMBERS'range loop
        number <= NUMBERS(l);
        wait for 1 ns;
        assert of_integer(a, number) = 0
          report "unsigned of_integer " & integer'image(W) & " " & integer'image(NUMBERS(l)) & " "
                 & integer'image(j)
          severity failure;
      end loop;
    end loop;
    wait;
  end process;
end;

entity t is
end;

architecture test of t is
  type integers is array (natural range <>) of integer;
  constant WIDTHS : integers := (8, 31, 32, 33, 40, 64, 65, 100);
  constant NUMBERS : integers := (-2147483648, -1, 3, 2147483647);
begin
  w : for i in WIDTHS'range generate
    n : for j in NUMBERS'range generate
      s : entity work.check_signed generic map (W => WIDTHS(i), K => NUMBERS(j));
      natural_only : if NUMBERS(j) >= 0 generate
        u : entity work.check_unsigned generic map (W => WIDTHS(i), K => NUMBERS(j));
      end generate;
    end generate;
  end generate;
  process
  begin
    wait for 200 ns;
    report "*-* All Finished *-*";
    wait;
  end process;
end;
