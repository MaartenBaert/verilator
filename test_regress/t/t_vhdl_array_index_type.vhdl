-- DESCRIPTION: Verilator: arrays indexed by boolean, bit, std_ulogic, character and enumerations
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package p is
  type table_t is array (std_ulogic, std_ulogic) of integer;
  type per_bool_t is array (boolean) of integer;
  constant table_c : table_t := ('0' => ('0' => 1, '1' => 2, others => 3),
                                 '1' => ('0' => 4, '1' => 5, 'Z' => 6, others => 7),
                                 others => (others => 9));
end package;

library ieee;
use ieee.std_logic_1164.all;
use work.p.all;

entity t is end entity;

architecture rtl of t is
  type color_t is (red, green, blue);
  type per_color_t is array (color_t) of integer;
  type part_color_t is array (color_t range <>) of integer;
  type weight_t is array (character range 'a' to 'z') of integer;
  type word_t is array (character range <>) of integer;
  type per_bit_t is array (bit, boolean) of integer;
  subtype known_t is std_ulogic range '0' to '1';
  type known_arr_t is array (known_t) of std_logic_vector(3 downto 0);
  subtype down_t is integer range 3 downto 1;
  type down_arr_t is array (down_t) of integer;
  constant weight_c : weight_t := ('a' => 1, 'c' to 'e' => 5, others => 0);
  constant word_c : word_t := ('x' => 10, 'y' => 20);
  constant bit_c : per_bit_t := ((1, 2), (3, 4));
  signal bool_s : per_bool_t := (10, 20);
  signal copy_s : per_bool_t;
  signal color_s : per_color_t := (blue => 3, others => 1);
  signal part_s : part_color_t(green to blue) := (7, 8);
  signal known_s : known_arr_t := ("0011", "1100");
  signal down_s : down_arr_t := (30, 20, 10);
  signal a, b : std_ulogic := '0';
  signal c : boolean := false;
  signal k : color_t := red;
  signal ch : character := 'a';
  signal bt : bit := '0';
  signal o1, o2, o3, o4, o5, o6 : integer;
  signal o7 : std_logic_vector(3 downto 0);
  function count(x : boolean) return integer is
    variable r : per_bool_t := (others => 1);
  begin
    r(true) := 5;
    for i in r'range loop
      r(i) := r(i) + 1;
    end loop;
    return r(x);
  end function;
begin
  o1 <= table_c(a, b);
  o2 <= bool_s(c);
  o3 <= color_s(k);
  o4 <= weight_c(ch);
  o5 <= bit_c(bt, c);
  o6 <= count(c);
  o7 <= known_s(a);
  gen : for i in boolean generate
    copy_s(i) <= bool_s(i);
  end generate;
  process
    variable n : integer := 0;
    variable s : string(1 to 5) := "     ";
  begin
    wait for 1 ns;
    assert o1 = 1 and o2 = 10 and o3 = 1 and o4 = 1 and o5 = 1 and o6 = 2 severity failure;
    assert o7 = "0011" severity failure;
    a <= '1';
    c <= true;
    k <= blue;
    ch <= 'd';
    bool_s(false) <= 99;
    wait for 1 ns;
    assert o1 = 4 and o2 = 20 and o3 = 3 and o4 = 5 and o5 = 2 and o6 = 6 severity failure;
    assert o7 = "1100" severity failure;
    b <= '1';
    c <= false;
    bt <= '1';
    ch <= 'b';
    bool_s(a = b) <= 77;
    part_s(k) <= 88;
    wait for 1 ns;
    assert o1 = 5 and o2 = 77 and o4 = 0 and o5 = 3 and part_s = (7, 88) severity failure;
    assert table_c('1', 'Z') = 6 and table_c('U', '0') = 9 and table_c('0', 'X') = 3
      severity failure;
    assert word_c('y') = 20 and word_c'length = 2 and word_c'left = 'x' severity failure;
    assert copy_s = (77, 20) and bool_s'high and part_s'left = green and weight_c'right = 'z' severity failure;
    -- The left element of a descending index subtype
    assert down_s(3) = 30 and down_s'left = 3 severity failure;
    for i in table_t'range(1) loop
      for j in std_ulogic loop
        n := n + table_c(i, j);
      end loop;
    end loop;
    assert n = 1 + 2 + 7 * 3 + 4 + 5 + 6 + 6 * 7 + 7 * 9 * 9 severity failure;
    n := 1;
    for i in character range 'v' to 'z' loop
      s(n) := i;
      n := n + 1;
    end loop;
    assert s = "vwxyz" severity failure;
    n := 0;
    for i in color_t range blue downto green loop
      n := 10 * n + color_s(i) + color_t'pos(i);
    end loop;
    assert n = 52 severity failure;
    n := 0;
    for i in down_t loop
      n := 10 * n + i;
    end loop;
    assert n = 321 severity failure;
    for i in false to true loop
      assert bool_s(i) = 77 or i severity failure;
    end loop;
    std.env.finish;
    wait;
  end process;
end architecture;
