-- DESCRIPTION: Verilator: null operands of the functions of the standard packages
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
  signal n : unsigned(0 downto 1);
  signal m : signed(3 to 2);
  signal u : unsigned(9 downto 6) := "0101";
  signal s : signed(2 to 5) := "1011";
  signal f : sfixed(-3 downto -5) := "101";
  signal nf : sfixed(0 downto 1);

  -- The length, left and right bound of a value
  procedure check(name : string; x : unsigned; length, left, right : integer) is
  begin
    assert x'length = length and x'left = left and x'right = right report "Wrong: " & name severity failure;
  end procedure;
  procedure check(name : string; x : signed; length, left, right : integer) is
  begin
    assert x'length = length and x'left = left and x'right = right report "Wrong: " & name severity failure;
  end procedure;
  function length(x : sfixed) return integer is
  begin
    return x'length;
  end function;
begin
  process
    variable count : integer := 0;
    impure function counted(x : unsigned) return unsigned is
    begin
      count := count + 1;
      return x;
    end function;
    impure function counted(x : sfixed) return sfixed is
    begin
      count := count + 1;
      return x;
    end function;
  begin
    wait for 1 ns;
    -- By the source of numeric_std these are the constant NAU or NAS (0 downto 1)
    check("u + n", u + n, 0, 0, 1);
    check("n - u", n - u, 0, 0, 1);
    check("n + 3", n + 3, 0, 0, 1);
    check("s * m", s * m, 0, 0, 1);
    check("m / s", m / s, 0, 0, 1);
    check("m mod s", m mod s, 0, 0, 1);
    check("s rem m", s rem m, 0, 0, 1);
    check("-m", -m, 0, 0, 1);
    check("abs m", abs m, 0, 0, 1);
    check("maximum(u, n)", maximum(u, n), 0, 0, 1);
    check("minimum(m, s)", minimum(m, s), 0, 0, 1);
    check("minimum(n, n)", minimum(n, n), 0, 0, 1);
    check("minimum(n, 3)", minimum(n, 3), 0, 0, 1);
    check("shift_left(n, 1)", shift_left(n, 1), 0, 0, 1);
    check("rotate_right(m, 1)", rotate_right(m, 1), 0, 0, 1);
    check("resize(u, 0)", resize(u, 0), 0, 0, 1);
    -- Not of a null operand, but of the size
    check("resize(n, 3)", resize(n, 3), 3, 2, 0);
    assert resize(n, 3) = 0 report "Wrong value of a resized null array" severity failure;
    check("u + 3", u + 3, 4, 3, 0);
    -- No comparison with a null array is true, but "/=" is
    assert not (n = n) and not (n < u) and not (n <= n) and not (u >= n) and not (n = 0) and not (3 > m)
      report "Wrong comparison" severity failure;
    assert n /= n and u /= n and m /= 0 and 1 /= m report "Wrong inequality" severity failure;
    assert not std_match(n, n) report "Wrong std_match" severity failure;
    assert to_integer(n) = 0 and to_integer(m) = 0 report "Wrong to_integer" severity failure;
    assert find_leftmost(n, '1') = -1 report "Wrong find_leftmost" severity failure;
    -- The predefined operators compare arrays without elements
    assert std_ulogic_vector(n) = std_ulogic_vector(m) and std_ulogic_vector(n) < std_ulogic_vector(u)
      report "Wrong predefined comparison" severity failure;
    assert and std_ulogic_vector(n) = '1' and (or n) = '0' report "Wrong reduction" severity failure;
    -- An operand is evaluated although the result does not depend on it
    check("counted(u) + n", counted(u) + n, 0, 0, 1);
    assert count = 1 report "Wrong count of a sum" severity failure;
    assert not (counted(n) = counted(u)) report "Wrong comparison of a call" severity failure;
    assert count = 3 report "Wrong count of a comparison" severity failure;
    assert to_integer(counted(n)) = 0 report "Wrong conversion of a call" severity failure;
    assert count = 4 report "Wrong count of a conversion" severity failure;
    assert to_integer(counted(f)) = 0 and count = 5 report "Wrong fixed conversion" severity failure;
    assert length(counted(f) + nf) = 0 and count = 6 report "Wrong fixed sum" severity failure;
    assert not (counted(f) < nf) and count = 7 report "Wrong fixed comparison" severity failure;
    std.textio.write(std.textio.output, "*-* All Finished *-*" & LF);
    std.env.finish;
  end process;
end architecture;
