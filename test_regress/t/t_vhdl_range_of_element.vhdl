-- DESCRIPTION: Verilator: VHDL slice by the range of an array element, a record field or a slice
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t_vhdl_range_of_element is
end;

architecture test of t_vhdl_range_of_element is
  type words is array (0 to 2) of std_logic_vector(6 downto 2);
  type pair is record
    f  : unsigned(8 downto 4);
    up : std_logic_vector(3 to 5);
  end record;
  type pairs is array (natural range <>) of pair;
  signal a : std_logic_vector(11 downto 0) := (others => '0');
  signal i : natural range 0 to 2 := 0;
  signal w : words;
  signal p : pairs(1 to 2);
  signal element, element_ref, field, field_ref, indexed, indexed_ref : std_logic_vector(4 downto 0);
  signal sliced, sliced_ref : std_logic_vector(3 downto 0);
  signal up, up_ref : std_logic_vector(0 to 2);
  signal target, target_ref, looped, looped_ref : std_logic_vector(11 downto 0);
begin
  w(0) <= a(4 downto 0);
  w(1) <= not a(w(1)'range);
  w(2) <= a(11 downto 7);
  p(1) <= (unsigned(a(p(1).f'range)), a(2 downto 0));
  p(2) <= (unsigned(a(4 downto 0)), a(5 downto 3));

  element <= a(w(i)'range);
  element_ref <= a(6 downto 2);
  field <= std_logic_vector(p(1).f);
  field_ref <= a(8 downto 4);
  indexed <= a(p(i / 2 + 1).f'range);
  indexed_ref <= a(8 downto 4);

  sliced <= a(a(9 downto 8)'range) & a(w(i)(5 downto 4)'range);
  sliced_ref <= a(9 downto 8) & a(5 downto 4);

  process (all)
    variable u : std_logic_vector(0 to 7);
    variable v : words;
    variable s : std_logic_vector(11 downto 0);
  begin
    u := a(7 downto 0);
    up <= u(p(1).up'range) xor p(2).up;
    up_ref <= u(3 to 5) xor p(2).up;
    -- As the target of a signal and of a variable
    target <= (others => '0');
    target(w(i)'range) <= w(i);
    target_ref <= "00000" & w(i) & "00";
    s := a;
    for k in v'range loop
      v(k) := w(k);
      s(v(k)'range) := s(v(k)'range) xor v(k);
    end loop;
    looped <= s;
    looped_ref <= a(11 downto 7) & (a(6 downto 2) xor w(0) xor w(1) xor w(2)) & a(1 downto 0);
  end process;

  process
  begin
    for k in 0 to 299 loop
      a <= std_logic_vector(to_unsigned((k * 2731 + 77) mod 4096, 12));
      i <= k mod 3;
      wait for 1 ns;
      assert element = element_ref report "element" severity failure;
      assert field = field_ref report "field" severity failure;
      assert indexed = indexed_ref report "indexed" severity failure;
      assert sliced = sliced_ref report "sliced" severity failure;
      assert up = up_ref report "up" severity failure;
      assert target = target_ref report "target" severity failure;
      assert looped = looped_ref report "looped" severity failure;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end;
