-- DESCRIPTION: Verilator: VHDL wide vectors next to an integer with the packages of Synopsys
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- See t_vhdl_wide_literal. The functions return the number of the first check that fails.

library ieee;
use ieee.std_logic_1164.all;
use ieee.std_logic_arith.all;

entity of_arith_signed is
  generic (W : positive; K : integer);
end;

architecture test of of_arith_signed is
  subtype num is signed(W - 1 downto 0);
  type nums is array (natural range <>) of num;
  function of_constant(a : num) return natural is
    constant v : num := conv_signed(K, W);
  begin
    if not (num'(a + K) = num'(a + v) and num'(K + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - K) = num'(a - v) and num'(K - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = K) = (a = v) and (a /= K) = (a /= v) and (a < K) = (a < v)) then
      return 3;
    end if;
    if not ((a <= K) = (a <= v) and (a > K) = (a > v) and (a >= K) = (a >= v)) then
      return 4;
    end if;
    if not ((K = a) = (v = a) and (K < a) = (v < a) and (K >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  function of_literal(a : num) return natural is
    constant v : num := conv_signed((-3), W);
  begin
    if not (num'(a + (-3)) = num'(a + v) and num'((-3) + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - (-3)) = num'(a - v) and num'((-3) - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = (-3)) = (a = v) and (a /= (-3)) = (a /= v) and (a < (-3)) = (a < v)) then
      return 3;
    end if;
    if not ((a <= (-3)) = (a <= v) and (a > (-3)) = (a > v) and (a >= (-3)) = (a >= v)) then
      return 4;
    end if;
    if not (((-3) = a) = (v = a) and ((-3) < a) = (v < a) and ((-3) >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  function of_integer(a : num; i : integer) return natural is
    constant v : num := conv_signed(i, W);
  begin
    if not (num'(a + i) = num'(a + v) and num'(i + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - i) = num'(a - v) and num'(i - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = i) = (a = v) and (a /= i) = (a /= v) and (a < i) = (a < v)) then
      return 3;
    end if;
    if not ((a <= i) = (a <= v) and (a > i) = (a > v) and (a >= i) = (a >= v)) then
      return 4;
    end if;
    if not ((i = a) = (v = a) and (i < a) = (v < a) and (i >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  constant VALUES : nums := (
    conv_signed(7, W),
    conv_signed(-5, W),
    conv_signed(-3, W),
    conv_signed(-1, W),
    conv_signed(0, W),
    conv_signed(-2147483648, W),
    conv_signed(2147483647, W));
  function all_of return natural is
  begin
    for j in VALUES'range loop
      if of_constant(VALUES(j)) + of_literal(VALUES(j)) + of_integer(VALUES(j), K) /= 0 then
        return j + 1;
      end if;
    end loop;
    return 0;
  end;
  constant ELABORATED : natural := all_of;
  signal number : integer := K;
  signal a : num := VALUES(0);
begin
  process
  begin
    assert ELABORATED = 0 report "elaboration" severity failure;
    for j in VALUES'range loop
      a <= VALUES(j);
      wait for 1 ns;
      assert of_constant(a) = 0 report "constant" severity failure;
      assert of_literal(a) = 0 report "literal" severity failure;
      assert of_integer(a, number) = 0 report "integer" severity failure;
    end loop;
    wait;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.std_logic_arith.all;

entity of_arith_unsigned is
  generic (W : positive; K : integer);
end;

architecture test of of_arith_unsigned is
  subtype num is unsigned(W - 1 downto 0);
  type nums is array (natural range <>) of num;
  function of_constant(a : num) return natural is
    constant v : num := conv_unsigned(K, W);
  begin
    if not (num'(a + K) = num'(a + v) and num'(K + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - K) = num'(a - v) and num'(K - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = K) = (a = v) and (a /= K) = (a /= v) and (a < K) = (a < v)) then
      return 3;
    end if;
    if not ((a <= K) = (a <= v) and (a > K) = (a > v) and (a >= K) = (a >= v)) then
      return 4;
    end if;
    if not ((K = a) = (v = a) and (K < a) = (v < a) and (K >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  function of_literal(a : num) return natural is
    constant v : num := conv_unsigned(3, W);
  begin
    if not (num'(a + 3) = num'(a + v) and num'(3 + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - 3) = num'(a - v) and num'(3 - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = 3) = (a = v) and (a /= 3) = (a /= v) and (a < 3) = (a < v)) then
      return 3;
    end if;
    if not ((a <= 3) = (a <= v) and (a > 3) = (a > v) and (a >= 3) = (a >= v)) then
      return 4;
    end if;
    if not ((3 = a) = (v = a) and (3 < a) = (v < a) and (3 >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  function of_integer(a : num; i : integer) return natural is
    constant v : num := conv_unsigned(i, W);
  begin
    if not (num'(a + i) = num'(a + v) and num'(i + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - i) = num'(a - v) and num'(i - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = i) = (a = v) and (a /= i) = (a /= v) and (a < i) = (a < v)) then
      return 3;
    end if;
    if not ((a <= i) = (a <= v) and (a > i) = (a > v) and (a >= i) = (a >= v)) then
      return 4;
    end if;
    if not ((i = a) = (v = a) and (i < a) = (v < a) and (i >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  constant VALUES : nums := (
    conv_unsigned(7, W),
    conv_unsigned(3, W),
    conv_unsigned(0, W),
    conv_unsigned(2147483647, W));
  function all_of return natural is
  begin
    for j in VALUES'range loop
      if of_constant(VALUES(j)) + of_literal(VALUES(j)) + of_integer(VALUES(j), K) /= 0 then
        return j + 1;
      end if;
    end loop;
    return 0;
  end;
  constant ELABORATED : natural := all_of;
  signal number : integer := K;
  signal a : num := VALUES(0);
begin
  process
  begin
    assert ELABORATED = 0 report "elaboration" severity failure;
    for j in VALUES'range loop
      a <= VALUES(j);
      wait for 1 ns;
      assert of_constant(a) = 0 report "constant" severity failure;
      assert of_literal(a) = 0 report "literal" severity failure;
      assert of_integer(a, number) = 0 report "integer" severity failure;
    end loop;
    wait;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.std_logic_arith.all;
use ieee.std_logic_signed.all;

entity of_signed is
  generic (W : positive; K : integer);
end;

architecture test of of_signed is
  subtype num is std_logic_vector(W - 1 downto 0);
  type nums is array (natural range <>) of num;
  function of_constant(a : num) return natural is
    constant v : num := conv_std_logic_vector(K, W);
  begin
    if not (num'(a + K) = num'(a + v) and num'(K + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - K) = num'(a - v) and num'(K - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = K) = (a = v) and (a /= K) = (a /= v) and (a < K) = (a < v)) then
      return 3;
    end if;
    if not ((a <= K) = (a <= v) and (a > K) = (a > v) and (a >= K) = (a >= v)) then
      return 4;
    end if;
    if not ((K = a) = (v = a) and (K < a) = (v < a) and (K >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  function of_literal(a : num) return natural is
    constant v : num := conv_std_logic_vector((-3), W);
  begin
    if not (num'(a + (-3)) = num'(a + v) and num'((-3) + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - (-3)) = num'(a - v) and num'((-3) - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = (-3)) = (a = v) and (a /= (-3)) = (a /= v) and (a < (-3)) = (a < v)) then
      return 3;
    end if;
    if not ((a <= (-3)) = (a <= v) and (a > (-3)) = (a > v) and (a >= (-3)) = (a >= v)) then
      return 4;
    end if;
    if not (((-3) = a) = (v = a) and ((-3) < a) = (v < a) and ((-3) >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  function of_integer(a : num; i : integer) return natural is
    constant v : num := conv_std_logic_vector(i, W);
  begin
    if not (num'(a + i) = num'(a + v) and num'(i + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - i) = num'(a - v) and num'(i - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = i) = (a = v) and (a /= i) = (a /= v) and (a < i) = (a < v)) then
      return 3;
    end if;
    if not ((a <= i) = (a <= v) and (a > i) = (a > v) and (a >= i) = (a >= v)) then
      return 4;
    end if;
    if not ((i = a) = (v = a) and (i < a) = (v < a) and (i >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  constant VALUES : nums := (
    conv_std_logic_vector(7, W),
    conv_std_logic_vector(-5, W),
    conv_std_logic_vector(-3, W),
    conv_std_logic_vector(-1, W),
    conv_std_logic_vector(0, W),
    conv_std_logic_vector(-2147483648, W),
    conv_std_logic_vector(2147483647, W));
  function all_of return natural is
  begin
    for j in VALUES'range loop
      if of_constant(VALUES(j)) + of_literal(VALUES(j)) + of_integer(VALUES(j), K) /= 0 then
        return j + 1;
      end if;
    end loop;
    return 0;
  end;
  constant ELABORATED : natural := all_of;
  signal number : integer := K;
  signal a : num := VALUES(0);
begin
  process
  begin
    assert ELABORATED = 0 report "elaboration" severity failure;
    for j in VALUES'range loop
      a <= VALUES(j);
      wait for 1 ns;
      assert of_constant(a) = 0 report "constant" severity failure;
      assert of_literal(a) = 0 report "literal" severity failure;
      assert of_integer(a, number) = 0 report "integer" severity failure;
    end loop;
    wait;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.std_logic_arith.all;
use ieee.std_logic_unsigned.all;

entity of_unsigned is
  generic (W : positive; K : integer);
end;

architecture test of of_unsigned is
  subtype num is std_logic_vector(W - 1 downto 0);
  type nums is array (natural range <>) of num;
  function of_constant(a : num) return natural is
    constant v : num := conv_std_logic_vector(K, W);
  begin
    if not (num'(a + K) = num'(a + v) and num'(K + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - K) = num'(a - v) and num'(K - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = K) = (a = v) and (a /= K) = (a /= v) and (a < K) = (a < v)) then
      return 3;
    end if;
    if not ((a <= K) = (a <= v) and (a > K) = (a > v) and (a >= K) = (a >= v)) then
      return 4;
    end if;
    if not ((K = a) = (v = a) and (K < a) = (v < a) and (K >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  function of_literal(a : num) return natural is
    constant v : num := conv_std_logic_vector(3, W);
  begin
    if not (num'(a + 3) = num'(a + v) and num'(3 + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - 3) = num'(a - v) and num'(3 - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = 3) = (a = v) and (a /= 3) = (a /= v) and (a < 3) = (a < v)) then
      return 3;
    end if;
    if not ((a <= 3) = (a <= v) and (a > 3) = (a > v) and (a >= 3) = (a >= v)) then
      return 4;
    end if;
    if not ((3 = a) = (v = a) and (3 < a) = (v < a) and (3 >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  function of_integer(a : num; i : integer) return natural is
    constant v : num := conv_std_logic_vector(i, W);
  begin
    if not (num'(a + i) = num'(a + v) and num'(i + a) = num'(v + a)) then
      return 1;
    end if;
    if not (num'(a - i) = num'(a - v) and num'(i - a) = num'(v - a)) then
      return 2;
    end if;
    if not ((a = i) = (a = v) and (a /= i) = (a /= v) and (a < i) = (a < v)) then
      return 3;
    end if;
    if not ((a <= i) = (a <= v) and (a > i) = (a > v) and (a >= i) = (a >= v)) then
      return 4;
    end if;
    if not ((i = a) = (v = a) and (i < a) = (v < a) and (i >= a) = (v >= a)) then
      return 5;
    end if;
    return 0;
  end;
  constant VALUES : nums := (
    conv_std_logic_vector(7, W),
    conv_std_logic_vector(3, W),
    conv_std_logic_vector(0, W),
    conv_std_logic_vector(2147483647, W));
  function all_of return natural is
  begin
    for j in VALUES'range loop
      if of_constant(VALUES(j)) + of_literal(VALUES(j)) + of_integer(VALUES(j), K) /= 0 then
        return j + 1;
      end if;
    end loop;
    return 0;
  end;
  constant ELABORATED : natural := all_of;
  signal number : integer := K;
  signal a : num := VALUES(0);
begin
  process
  begin
    assert ELABORATED = 0 report "elaboration" severity failure;
    for j in VALUES'range loop
      a <= VALUES(j);
      wait for 1 ns;
      assert of_constant(a) = 0 report "constant" severity failure;
      assert of_literal(a) = 0 report "literal" severity failure;
      assert of_integer(a, number) = 0 report "integer" severity failure;
    end loop;
    wait;
  end process;
end;

entity t is
end;

architecture test of t is
  type integers is array (natural range <>) of integer;
  constant WIDTHS : integers := (32, 33, 40, 65, 100);
  constant NUMBERS : integers := (-2147483648, -1, 3, 2147483647);
begin
  w : for i in WIDTHS'range generate
    n : for j in NUMBERS'range generate
      s : entity work.of_arith_signed generic map (W => WIDTHS(i), K => NUMBERS(j));
      v : entity work.of_signed generic map (W => WIDTHS(i), K => NUMBERS(j));
      natural_only : if NUMBERS(j) >= 0 generate
        u : entity work.of_arith_unsigned generic map (W => WIDTHS(i), K => NUMBERS(j));
        x : entity work.of_unsigned generic map (W => WIDTHS(i), K => NUMBERS(j));
      end generate;
    end generate;
  end generate;
  process
  begin
    wait for 100 ns;
    report "*-* All Finished *-*";
    wait;
  end process;
end;
