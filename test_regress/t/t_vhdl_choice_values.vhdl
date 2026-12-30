-- DESCRIPTION: Verilator: values of a VHDL choice
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Which values a choice holds: null ranges and null subtypes hold none, in a case, a selected
-- assignment, a case generate and an aggregate (IEEE 1076-2008 9.3.3.3, 10.9, 11.8)
package choice_pkg is
  constant HI : integer := 3;
  subtype none_t is integer range 9 to 3;
  subtype mid_t is integer range 4 to 7;
  type e is (a, b, c, d);
  subtype e_none_t is e range d to b;
  subtype e_mid_t is e range c downto b;
  type e_arr_t is array (e range <>) of bit;
  constant E_ARR : e_arr_t(b to c) := "00";
  subtype lower_t is character range 'a' to 'z';
  subtype upper_t is character range 'Z' downto 'A';
  subtype no_char_t is character range 'Z' to 'A';
  subtype no_bit_t is bit range '0' downto '1';
  subtype no_bool_t is boolean range true to false;
end package;

library ieee;
use ieee.std_logic_1164.all;
use work.choice_pkg.all;

entity choice_dut is
  port (i : in integer range 0 to 31; s : in e; o1, o2, o3, o4 : out integer;
        z : out std_logic);
end entity;

architecture rtl of choice_dut is
  type arr_t is array (0 to 31) of integer range 0 to 9;
  type map_t is array (e) of integer range 0 to 9;
  constant K : arr_t := (none_t => 1, mid_t => 2, 9 downto 20 => 3, HI downto 2 => 4,
                         integer range 30 to 31 => 5, others => 6);
  constant M : map_t := (e_none_t => 1, E_ARR'range => 2, a => 3, d => 4);
begin
  -- Wide ranges, one of which is null
  process (all) begin
    case i is
      when 31 downto HI + 4 => o1 <= 1;
      when 20 to 1 | none_t => o1 <= 2;
      when 0 to 6 => o1 <= 3;
    end case;
  end process;
  with i select o2 <=
    1 when 9 to 3, 2 when none_t, 3 when integer range 4 to 5, 4 when mid_t'high | 6,
    5 when others;
  with s select z <= 'Z' when E_ARR'range, '0' when e range d to b, '1' when a | d;
  o3 <= K(i);
  o4 <= M(s);
end architecture;

use work.choice_pkg.all;
library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture sim of t is
  signal i : integer range 0 to 31 := 0;
  signal s : e := a;
  signal o1, o2, o3, o4 : integer;
  signal z : std_logic;
  type ints_t is array (natural range <>) of integer;
  signal g : ints_t(0 to 7);

  function kind(ch : character) return integer is
  begin
    case ch is
      when no_char_t => return 0;
      when lower_t => return 1;
      when upper_t => return 2;
      when '9' to '0' => return 3;
      when '0' to '9' => return 4;
      when others => return 5;
    end case;
  end function;

  function bits(b : bit; c : boolean) return integer is
    variable n : integer := 0;
  begin
    case b is
      when no_bit_t => n := 1;
      when '1' => n := 2;
      when '0' => n := 3;
    end case;
    case c is
      when no_bool_t => return n + 10;
      when true => return n + 20;
      when false => return n + 30;
    end case;
  end function;

  function letters return integer is
    variable n : integer := 0;
  begin
    for ch in no_char_t loop n := n + 1000; end loop;
    for b in no_bit_t loop n := n + 1000; end loop;
    for b in no_bool_t loop n := n + 1000; end loop;
    for ch in lower_t loop n := n + kind(ch); end loop;
    return n;
  end function;
begin
  dut : entity work.choice_dut port map (i, s, o1, o2, o3, o4, z);

  gen : for n in g'range generate
    pick : case n generate
      when 9 to 3 | none_t => g(n) <= 1;
      when mid_t => g(n) <= 2;
      when 0 downto 1 => g(n) <= 3;
      when others => g(n) <= 4;
    end generate;
  end generate;

  process
    variable ch : upper_t := 'M';
    variable b : bit := '0';
    variable count : integer := 0;
  begin
    for n in 0 to 31 loop
      i <= n;
      s <= e'val(n mod 4);
      wait for 1 ns;
      assert (n >= 7 and o1 = 1) or (n < 7 and o1 = 3) report "case " & integer'image(n) severity failure;
      if n = 4 or n = 5 then
        assert o2 = 3 severity failure;
      elsif n = 6 or n = 7 then
        assert o2 = 4 severity failure;
      else
        assert o2 = 5 severity failure;
      end if;
      if n >= 4 and n <= 7 then
        assert o3 = 2 severity failure;
      elsif n = 2 or n = 3 then
        assert o3 = 4 severity failure;
      elsif n >= 30 then
        assert o3 = 5 severity failure;
      else
        assert o3 = 6 severity failure;
      end if;
      case s is
        when a => assert o4 = 3 and z = '1' severity failure;
        when e_mid_t => assert o4 = 2 and z /= '1' severity failure;
        when e_none_t => assert false severity failure;
        when d => assert o4 = 4 and z = '1' severity failure;
      end case;
    end loop;
    assert g = (4, 4, 4, 4, 2, 2, 2, 2) severity failure;
    assert kind('a') = 1 and kind('z') = 1 and kind('A') = 2 and kind('Z') = 2 severity failure;
    assert kind('5') = 4 and kind('{') = 5 and kind('@') = 5 severity failure;
    assert letters = 26 severity failure;
    assert bits('0', true) = 23 and bits('1', false) = 32 severity failure;
    for k in 0 to 1 loop
      assert bits(b, b = '0') = 23 - k + k * 10 severity failure;
      for c in no_char_t loop count := count + 1; end loop;
      for c in no_bit_t loop count := count + 1; end loop;
      b := not b;
    end loop;
    assert count = 0 severity failure;
    assert no_bit_t'low = '1' and no_bit_t'high = '0' and not no_bit_t'ascending severity failure;
    assert no_bool_t'left and no_bool_t'low and not no_bool_t'high and no_bool_t'ascending
      severity failure;
    -- A character subtype has its own bounds
    assert upper_t'left = 'Z' and upper_t'low = 'A' and not upper_t'ascending severity failure;
    assert character'pos(lower_t'high) = 122 and character'right = character'val(255)
      severity failure;
    case ch is
      when 'A' to 'L' => assert false severity failure;
      when 'Z' downto 'M' => null;
    end case;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
