-- DESCRIPTION: Verilator: VHDL numbers wider than 32 bits, at elaboration and at run time
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- An integer literal next to a wide vector keeps its sign in all bits. A universal integer, such as
-- the quotient of two times, has 64 bits until its context asks for an integer (IEEE 1076-2008
-- 5.2.4.2, 9.3.6). Each value is calculated in a constant and from signals.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end;

architecture test of t is
  constant W : integer := 40;
  subtype wide is signed(W - 1 downto 0);
  type wides is array (natural range <>) of wide;
  type bools is array (natural range <>) of boolean;
  type reals is array (natural range <>) of real;

  function sums(a : wide) return wides is
  begin
    return (a + (-3), a - (-3), (-5) - a, a / (-3), a mod (-3), a rem (-3), -3 + a, (-100) / a,
            abs a, a sra 1);
  end;
  constant sum_of_7 : wides(0 to 9)
    := (to_signed(4, W), to_signed(10, W), to_signed(-12, W), to_signed(-2, W), to_signed(-2, W),
        to_signed(1, W), to_signed(4, W), to_signed(-14, W), to_signed(7, W), to_signed(3, W));
  function tests(a : wide) return bools is
  begin
    return (a > -2, a = -5, (-5) < a, a <= -1, a /= -5, a >= -5);
  end;

  function quotients(a, b : time) return reals is
  begin
    return (real(a / b), real((a / b) * 2), real((a / b) / 2), real(1 + a / b), real(-(a / b)),
            real(abs (a / b)), real((a / b) mod 7), real((a / b) rem 7), real(a / 1 ns) * 1.0e-9,
            real(time'pos(a) / 1000000), real(100000 * (a / b)), real((a / b) - (a / b)));
  end;
  function quotient_tests(a, b : time) return bools is
  begin
    return (a / b > 3, a / b < -3, 2 * (a / b) > 2147483647, time'pos(a) > 3,
            (a / b) mod 1000 = 0, a / b = a / b + 0);
  end;
  function vector(a, b : signed(3 downto 0)) return std_logic_vector is
  begin
    return std_logic_vector(a * b);
  end;

  signal seven : wide := to_signed(7, W);
  signal minus5 : wide := to_signed(-5, W);
  signal long : time := 5 sec;
  signal short : time := 1 ns;
  signal x, y : signed(3 downto 0) := "0101";
  constant K_SUMS : wides := sums(to_signed(7, W));
  constant K_TESTS : bools := tests(to_signed(-5, W));
  constant K_QUOTIENTS : reals := quotients(5 sec, 1 ns);
  constant K_QTESTS : bools := quotient_tests(5 sec, 1 ns);
  constant K_NEGATIVE : reals := quotients(-(5 sec), 3 ns);
  constant K_VECTOR : std_logic_vector := vector("0101", "0101");
  constant QUOTIENTS_5S : reals
    := (5.0e9, 1.0e10, 2.5e9, 5000000001.0, -5.0e9, 5.0e9, 2.0, 2.0, 5.0, 5.0e9, 5.0e14, 0.0);
  constant NEGATIVE_5S : reals
    := (-1666666666.0, -3333333332.0, -833333333.0, -1666666665.0, 1666666666.0, 1666666666.0,
        0.0, 0.0, -5.0, -5.0e9, -166666666600000.0, 0.0);
begin
  process
    variable count : integer := 0;
    variable small : integer;
  begin
    wait for 1 ns;
    assert K_SUMS = sum_of_7 severity failure;
    assert sums(seven) = sum_of_7 severity failure;
    assert K_TESTS = (false, true, false, true, false, true) severity failure;
    assert tests(minus5) = (false, true, false, true, false, true) severity failure;
    assert tests(seven) = (true, false, true, false, true, true) severity failure;
    for i in QUOTIENTS_5S'range loop
      assert abs (K_QUOTIENTS(i) - QUOTIENTS_5S(i)) < 1.0e-3 severity failure;
      assert abs (K_NEGATIVE(i) - NEGATIVE_5S(i)) < 1.0e-3 severity failure;
    end loop;
    assert abs (real(long / short) - 5.0e9) < 1.0e-3 severity failure;
    assert abs (real((-long) / (3 * short)) * 2.0 + 3333333332.0) < 1.0e-3 severity failure;
    assert quotients(long, short) = K_QUOTIENTS severity failure;
    assert quotients(-long, 3 * short) = K_NEGATIVE severity failure;
    assert K_QTESTS = (true, false, true, true, true, true) severity failure;
    assert quotient_tests(long, short) = K_QTESTS severity failure;
    -- An integer from here on
    small := long / (1000 * short);
    assert small = 5000000 severity failure;
    small := (-long / (3 * short)) rem 1000000007;
    assert small = -666666659 severity failure;
    small := 7 * (4 * short / short);
    assert small = 28 and (3 * short / short) * short = 3 ns severity failure;
    for i in 0 to (4 * short / short) * 2 loop
      count := count + i;
    end loop;
    assert count = 36 severity failure;
    assert K_VECTOR = "00011001" and vector(x, y) = K_VECTOR severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end;
