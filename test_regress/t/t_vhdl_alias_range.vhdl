-- DESCRIPTION: Verilator: VHDL aliases of slices whose range another name gives
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- An alias with an open mark has the index range of its object: also where the object is a slice
-- by a subtype mark or by 'range of a field, an element or a slice, or a deferred constant.

package p is
  type int_array_t is array (natural range <>) of integer;
  type letter_t is (a, b, c, d);
  type letters_t is array (letter_t range <>) of integer;
  subtype middle_t is letter_t range b to c;
  subtype low_t is integer range 2 downto 1;
  type rec_t is record
    f : bit_vector(2 downto 1);
  end record;
  type recs_t is array (0 to 1) of rec_t;
  type matrix_t is array (0 to 1, 0 to 2) of bit_vector(1 downto 0);
  type column_t is array (0 to 1, 0 to 0) of integer;

  constant late : int_array_t(3 to 6);
  constant late_open : int_array_t;
  constant late_bits : bit_vector(5 downto 2);
  alias late_a : int_array_t is late;
  alias late_bits_a : bit_vector is late_bits;
  constant late_left : integer := late_a'left;
  function sum return integer;
end package;

package body p is
  constant late : int_array_t(3 to 6) := (5, 6, 7, 8);
  constant late_open : int_array_t := (1, 2);
  constant late_bits : bit_vector(5 downto 2) := "0110";

  function sum return integer is
    variable s : integer := 0;
  begin
    for i in late_a'range loop
      s := s + late_a(i);
    end loop;
    return s;
  end function;
end package body;

-- The aliases of an entity and its other declarations are in order
entity child is
  port (x : in bit_vector(7 downto 4); y, z : out integer);
  alias x_a : bit_vector is x;
  constant left : integer := x_a'left;
  signal s : bit_vector(x_a'range);
  alias s_a : bit_vector is s;
  constant right : integer := s_a'right;
end entity;

architecture rtl of child is
begin
  s <= x;
  y <= left * 10 + right;
  z <= 1 when s_a(6) = '1' else 0;
end architecture;

use work.p.all;
use std.textio.all;

entity t is
end entity;

architecture rtl of t is
  signal r : rec_t;
  signal rs : recs_t;
  signal v : int_array_t(3 downto 0) := (4, 3, 2, 1);
  signal l : letters_t(a to d) := (1, 2, 3, 4);
  signal u : int_array_t(0 to 3) := (1, 2, 3, 4);
  signal bits : bit_vector(3 downto 0) := "0100";

  alias by_field : int_array_t is v(r.f'range);
  alias by_element : int_array_t is v(rs(1).f'range);
  alias by_slice : int_array_t is v(bits(2 downto 1)'range);
  alias by_mark : letters_t is l(middle_t);
  alias by_int_mark : int_array_t is v(low_t);
  alias by_reverse : int_array_t is u(r.f'reverse_range);
  alias bits_by_field : bit_vector is bits(r.f'range);

  signal m : matrix_t := (others => (others => "10"));
  signal m_element : m'element;
  type pair_t is array (0 to 1) of m'element;
  signal pair : pair_t := ("01", "10");
  alias m_a : m'element is m(1, 2);
  signal n : column_t := (others => (others => 7));
  signal negative : n'element := -5;

  signal by_slice_bits : bit_vector(0 to 1);

  signal child_x : bit_vector(7 downto 4) := "0100";
  signal child_y, child_z, total : integer;
begin
  u_child : entity work.child port map (child_x, child_y, child_z);

  m_element <= m(0, 1);
  by_slice_bits <= bits(bits(2 downto 1)'range);

  process (all)
    alias here : letters_t is l(middle_t);
    variable s : integer;
  begin
    s := 0;
    for i in here'range loop
      s := s + here(i);
    end loop;
    total <= s;
  end process;

  -- The subtype of an access value is the access type
  process
    variable text : line;
    variable same : text'subtype;
    variable value : integer;
  begin
    write(same, string'("12"));
    write(same, 3);
    read(same, value);
    assert value = 123 severity failure;
    wait;
  end process;

  process
    variable s : integer := 0;
  begin
    wait for 1 ns;
    assert by_field'length = 2 and by_field'left = 2 and by_field = (3, 2) severity failure;
    for i in by_field'range loop
      s := s * 10 + by_field(i);
    end loop;
    assert s = 32 severity failure;
    assert by_element'length = 2 and by_element(1) = 2 severity failure;
    assert by_slice'left = 2 and by_slice(2) = 3 severity failure;
    assert by_mark'length = 2 and by_mark'left = b and by_mark(c) = 3 severity failure;
    assert by_int_mark'length = 2 and by_int_mark(1) = 2 severity failure;
    assert by_reverse'left = 1 and by_reverse'right = 2 and by_reverse(2) = 3 severity failure;
    assert bits_by_field'left = 2 and bits_by_field = "10" severity failure;
    assert total = 5 and by_slice_bits = "10" severity failure;

    assert sum = 26 and late_a'left = 3 and late_a'length = 4 and late_left = 3 severity failure;
    assert late_a(u(3)) = 6 and late_open(1) = 2 severity failure;
    assert late_bits_a'left = 5 and late_bits_a(4 downto 3) = "11" severity failure;

    assert m_element = "10" and m_element'length = 2 and pair(1) = "10" severity failure;
    assert m_a = "10" and negative < 0 and negative / 2 = -2 severity failure;

    assert child_y = 74 and child_z = 1 severity failure;
    wait;
  end process;
end architecture;
