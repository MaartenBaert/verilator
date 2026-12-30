-- DESCRIPTION: Verilator: VHDL 'Z' stored in a variable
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
end entity;

architecture sim of t is
  type arr_t is array (0 to 2) of std_logic;
  type rec_t is record
    bit0 : std_logic;
    vec : std_logic_vector(3 downto 0);
    num : integer;
  end record;
  type recs_t is array (0 to 1) of rec_t;

  signal one : std_logic := '1';
  signal n : integer := 2;
  signal zeros : std_logic_vector(3 downto 0) := "0000";
  -- With a pull to '0', which shows the elements that are released
  signal s : arr_t;
  signal probe : std_logic_vector(3 downto 0);
  signal allv : std_logic_vector(3 downto 0);

  function make(k : integer) return arr_t is
    variable l : arr_t;
  begin
    l := ('1', 'Z', '1');
    if k = 2 then
      l(0) := 'Z';
    end if;
    return l;
  end function;

  impure function pick(k : integer) return std_logic_vector is
    constant z : std_logic_vector(3 downto 0) := (one, 'Z', '1', one);
  begin
    if k = 2 then
      return z;
    end if;
    return "111Z";
  end function;

  procedure drive(x : out arr_t; y : inout arr_t; z : in arr_t; w : out arr_t) is
    variable init : arr_t := (one, 'Z', one);
  begin
    x := ('Z', '1', '1');
    y := (y(0), 'Z', z(1));
    w := init;
  end procedure;

begin
  s <= (others => 'L');
  probe <= "LLLL";
  allv <= "LLLL";

  process
    variable a, b, c : arr_t;
    variable v : std_logic_vector(3 downto 0);
    variable u : unsigned(3 downto 0);
    variable i : signed(0 to 2);
    variable r : rec_t;
    variable rs : recs_t;
    variable init : arr_t := (one, 'Z', '1');
    variable x, y, z : std_logic;
    variable same : boolean;
    procedure check_array(v : arr_t; expected : bit_vector(0 to 2)) is
    begin
      s <= v;
      wait for 1 ns;
      for i in v'range loop
        assert to_x01(s(i)) = to_stdulogic(expected(i)) severity failure;
      end loop;
    end procedure;
    procedure check(v : std_logic_vector; expected : std_logic_vector) is
    begin
      probe <= (others => '0');
      probe(v'length - 1 downto 0) <= v;
      wait for 1 ns;
      assert to_x01(probe(v'length - 1 downto 0)) = expected severity failure;
    end procedure;
  begin
    check_array(init, "101");
    init(2) := 'Z';
    check_array(init, "100");
    -- Every position, positional, named and others
    a := ('Z', '1', '1');
    check_array(a, "011");
    a := ('1', 'Z', '1');
    check_array(a, "101");
    a := ('1', '0', 'Z');
    check_array(a, "100");
    a := (1 => 'Z', others => '1');
    check_array(a, "101");
    a := (0 => '1', others => 'Z');
    check_array(a, "100");
    v := "1Z01";
    check(v, "1001");
    v := one & "Z1" & one;
    check(v, "1011");
    u := "11Z1";
    check(std_logic_vector(u), "1101");
    i := ('Z', '1', 'Z');
    check(std_logic_vector(i), "010");
    -- An element, a run-time element and slices
    v := "1111";
    v(0) := 'Z';
    v(n) := 'Z';
    check(v, "1010");
    v(3 downto 2) := "Z1";
    v(n - 1 downto 0) := (others => 'Z');
    check(v, "0100");
    -- Records
    r := ('1', "1Z01", 7);
    assert r.bit0 = '1' and r.num = 7 severity failure;
    check(r.vec, "1001");
    r.vec := (others => 'Z');
    assert r.bit0 = '1' and r.num = 7 severity failure;
    check(r.vec, "0000");
    rs := (('1', "1Z01", 7), ('Z', "111Z", 9));
    assert rs(0).num = 7 severity failure;
    check(rs(0).vec, "1001");
    assert rs(1).num = 9 severity failure;
    check(rs(1).vec, "1110");
    probe <= (0 => rs(1).bit0, others => '1');
    wait for 1 ns;
    assert to_x01(probe) = "1110" severity failure;
    -- An aggregate target and conditional assignments
    (x, y, z) := std_logic_vector'("1Z1");
    check(x & y & z, "101");
    a := ('1', '1', 'Z') when n = 3 else ('Z', '1', one);
    check_array(a, "011");
    case n is
      when 1 => a := ('Z', '1', '1');
      when others => a := ('1', 'Z', one);
    end case;
    check_array(a, "101");
    -- Function results and procedure parameters
    a := make(n);
    check_array(a, "001");
    a := make(1);
    check_array(a, "101");
    v := pick(n);
    check(v, "1011");
    b := ('1', '1', '1');
    drive(a, b, ('1', 'Z', '1'), c);
    check_array(a, "011");
    check_array(b, "100");
    check_array(c, "101");
    -- No value equals a 'Z', also not a '0'
    same := zeros = "000Z";
    assert not same severity failure;
    same := zeros /= "000Z";
    assert same severity failure;
    same := (zeros & 'Z') = "00000";
    assert not same severity failure;
    -- A variable read by a signal assignment
    a := ('1', 'Z', '1');
    s <= a;
    wait for 1 ns;
    assert to_x01(s(0)) = '1' and to_x01(s(1)) = '0' and to_x01(s(2)) = '1' severity failure;
    assert to_x01(allv) = "1101" severity failure;
    zeros <= "0010";
    wait for 1 ns;
    assert to_x01(allv) = "0000" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;

  process (all)
    variable v : std_logic_vector(3 downto 0);
  begin
    v := (others => 'Z');
    if zeros = "0000" then
      v := "11Z1";
    end if;
    allv <= v;
  end process;
end architecture;
