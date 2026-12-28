-- DESCRIPTION: Verilator: a value has the base type that its declaration gives it
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  generic (n : natural := 0);
end entity t;

architecture sim of t is
  type len is range 0 to 1000000 units mm; cm = 10 mm; end units;
  type string is array (natural range <>) of bit;  -- Not that of the package standard
  type ints is array (0 to 1) of integer range -8 to 7;
  type rec is record
    elem : signed;
  end record;
  subtype yes is boolean range true to true;
  signal s, u : signed(7 downto 0);
  signal l : len := 25 mm;
  signal v : std_logic_vector(3 downto 0) := "1010";
  signal i : integer := 7;
  signal str : string(0 to 2) := "101";
  signal sure : yes := true;
  constant k : string := "11";
begin
  process
    variable p, q : ints;
    variable c : integer := 0;
  begin
    s <= x"f1";
    u <= x"0e";
    wait for 1 ns;
    -- A slice of one element and a concatenation are signed too
    assert s(0 downto 0) < u(0 downto 0) and s(0 downto 0) < 0 severity failure;
    assert to_integer(s(0 downto 0)) = -1 and resize(s(4 downto 4), 3) = "111" severity failure;
    assert (s(0) & u(0)) < signed'("00") and signed'(s(0) & u(0)) < 0 severity failure;
    assert (s(0) & u(0)) / signed'("01") = -2 severity failure;
    assert resize(s(0) & u(1 downto 0), 5) = "11110" severity failure;
    assert signed'(s(0), u(0)) = -2 and signed'(1 downto 0 => s(0)) = -1 severity failure;
    assert unsigned(s(0 downto 0)) > 0 and unsigned(signed'(s(0) & u(0))) > 0 severity failure;
    assert not (rec'(elem => s(0 downto 0)) = rec'(elem => "11")) severity failure;
    -- An operator with one bit keeps the sign too, and a conversion takes it away
    assert (s or v(0)) < u and u > (v(1) and s) and (s xor v(0)) < 0 severity failure;
    assert minimum(u, s xor v(0)) = -15 and resize(s and v(1), 9) = "111110001" severity failure;
    assert shift_right(s or v(0), 1) = -8 and (s or v(0)) * u = -210 severity failure;
    assert unsigned(s or v(0)) > unsigned(u) and unsigned(s xor u) > 14 severity failure;
    -- The smaller one of numbers, and of arrays
    assert minimum(s(3 downto 0), u(3 downto 0)) = -2 severity failure;
    assert maximum(s(3 downto 0), u) = 14 and minimum(u, s(3 downto 0)) = 1 severity failure;
    assert maximum(s(0 downto 0), u(0 downto 0)) = 0 severity failure;
    assert minimum(s, 2) = -15 and maximum(-3, s) = -3 severity failure;
    p := (to_integer(s(4 downto 0)) + 8, 1);
    q := (to_integer(u) / 2, 0);
    assert minimum(p, q) = (-7, 1) and maximum(p, q) = (7, 0) severity failure;
    assert maximum(std_logic_vector'("1"), std_logic_vector'("01")) = "1" severity failure;
    -- The right operand of a short circuit need not exist
    if n /= 0 and i / n > 1 then
      report "divided" severity failure;
    end if;
    if n = 0 or v(3 downto 4 - n) = v(n - 1 downto 0) then
      c := len'pos(l);
    end if;
    assert c = 25 severity failure;
    -- Own types with the names of others
    assert str = "101" and str & k = "10111" and str(1) = '0' severity failure;
    str <= "01" & '1';
    wait for 1 ns;
    assert str = string'("011") and str'length = 3 and k'left = 0 severity failure;
    case sure is
      when true => c := 1;
    end case;
    assert c = 1 severity failure;
    report "done";
    wait;
  end process;
end architecture sim;
