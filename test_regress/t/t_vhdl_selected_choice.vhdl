-- DESCRIPTION: Verilator: selected assignment forms and std_logic case choices
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture a of t is
  type r is record a, b : std_logic; end record;
  signal x : r := ('1', '0');
  signal s, sl : std_logic := '0';
  signal z : std_logic;
  signal sel : integer := 0;
  signal v : std_logic_vector(7 downto 0) := x"81";
  signal i1, i2, i3 : integer := -1;
  signal q1, q2, p1, p2 : std_logic := 'U';
  signal pv : bit_vector(1 downto 0) := "10";
  signal bsel : std_logic;
  signal mm : std_logic_vector(1 downto 0) := "00";

  function letter (c : character) return integer is
  begin
    case c is
      when 'X' => return 1;
      when 'Z' => return 2;
      when 'L' => return 3;
      when '0' => return 4;
      when others => return 5;
    end case;
  end function;

  function word (s : string) return integer is
  begin
    case s is
      when "UP" => return 1;
      when "ZL" => return 2;
      when others => return 3;
    end case;
  end function;

  function classify (c : std_logic) return integer is
  begin
    case c is
      when 'U' | 'X' | 'W' | '-' => return 1;
      when '0' | 'L' => return 2;
      when '1' | 'H' => return 3;
      when others => return 4;
    end case;
  end function;
begin
  with v select? i1 <=
    1 when "1-------",
    2 when "01------",
    0 when others;

  with sel select (q1, q2) <=
    std_logic_vector'("01") when 0,
    "10" when others;

  with bit_vector'(to_bit(s), to_bit(sl)) select bsel <=
    '0' when "00",
    '1' when "01",
    '0' when "10",
    '1' when "11";

  (a => p1, b => p2) <= x;

  p0 : process (s) is
  begin
    case s is
      when '0' => i2 <= 1;
      when 'L' => i2 <= 2;
      when others => i2 <= 0;
    end case;
  end process;

  p9 : process (s) is
  begin
    case s is
      when 'U' | 'X' | 'W' | 'Z' | '-' => i3 <= 1;
      when '0' | 'L' => i3 <= 2;
      when '1' | 'H' => i3 <= 0;
    end case;
  end process;

  z <= 'Z' when sel = 1 else '1' when sel = 2 else '0';

  process
    variable v1 : integer;
    variable a1, a2 : std_logic;
    constant cz : std_logic := 'Z';
    constant cl : std_logic := 'L';
    variable vm : std_logic_vector(1 downto 0);
  begin
    wait for 1 ns;
    assert i1 = 1 report "select? 1" severity failure;
    assert q1 = '0' and q2 = '1' report "aggregate target" severity failure;
    assert p1 = '1' and p2 = '0' report "record aggregate target" severity failure;
    assert bsel = '0' report "aggregate selector" severity failure;
    assert i2 = 1 report "0 and L arms" severity failure;
    assert i3 = 2 report "all nine" severity failure;
    case z is
      when '0' => v1 := 1;
      when 'Z' => v1 := 2;
      when others => v1 := 3;
    end case;
    assert v1 = 1 report "z is 0" severity failure;
    with sel select v1 := 10 when 0, 22 when 5, 2 when others;
    assert v1 = 10 report "sequential selected" severity failure;
    with sel select (a1, a2) := std_logic_vector'("01") when 0, "10" when others;
    assert a1 = '0' and a2 = '1' report "sequential aggregate" severity failure;
    with v select? v1 := 2 when "1-------", 3 when others;
    assert v1 = 2 report "sequential select?" severity failure;
    case cz is
      when '0' => v1 := 1;
      when 'Z' => v1 := 2;
      when others => v1 := 3;
    end case;
    assert v1 = 2 report "constant Z selector" severity failure;
    case cl is
      when 'L' => v1 := 1;
      when others => v1 := 3;
    end case;
    assert v1 = 1 report "constant L selector" severity failure;
    assert classify(s) = 2 report "function choices" severity failure;
    assert classify('1') = 3 report "function choices constant" severity failure;
    vm := mm;
    case vm is
      when "00" | "LL" => v1 := 1;
      when "0X" | "UU" => v1 := 2;
      when others => v1 := 3;
    end case;
    assert v1 = 1 report "vector choices" severity failure;
    s <= '1';
    sel <= 1;
    v <= x"41";
    wait for 1 ns;
    assert i1 = 2 report "select? 2" severity failure;
    assert q1 = '1' and q2 = '0' report "aggregate target 2" severity failure;
    assert i2 = 0 and i3 = 0 report "1" severity failure;
    case z is
      when '0' => v1 := 1;
      when 'Z' => v1 := 2;
      when others => v1 := 3;
    end case;
    -- No value is 'Z', and a released signal reads as '0'
    assert v1 = 1 report "case on a released signal" severity failure;
    a1 := '1';
    case a1 is
      when '1' => v1 := 0;
      when others => v1 := 1;
    end case;
    assert letter('X') = 1 and letter('Z') = 2 and letter('L') = 3 and letter('0') = 4
      report "character choices" severity failure;
    assert word("UP") = 1 and word("ZL") = 2 and word("NO") = 3
      report "string choices" severity failure;
    report "All Finished";
    std.env.finish;
  end process;
end architecture;
