-- DESCRIPTION: Verilator: scalar subranges and subtype names as ranges
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package k is
  type sa_t is array (0 to 1) of std_logic_vector(3 downto 0);
  constant s : sa_t := ("0101", "0011");
end package;

library ieee;
use ieee.std_logic_1164.all;
use work.k.all;

entity t is
end entity;

architecture a of t is
  subtype b01 is std_logic range '0' to '1';
  subtype b10 is std_logic range '1' downto '0';
  subtype tb is boolean range true to true;
  subtype fb is boolean range false to true;
  subtype bt is bit range '1' to '1';
  type m is array (natural range <>, natural range <>) of integer;
  subtype r1 is integer range 0 to 1;
  subtype sm is m(r1, r1);
  type mb is array (integer range <>, boolean range <>) of integer;
  subtype r2 is integer range 2 to 3;
  subtype smb is mb(r2, fb);
  type av is array (0 to 1) of std_logic_vector(7 downto 0);
  signal x01 : b01;
  signal x10 : b10;
  signal xt : tb;
  signal xbt : bt;
  signal mm : sm := ((1, 2), (3, 4));
  signal mbb : smb := ((5, 6), (7, 8));
  signal arr : av := (x"12", x"34");
  signal e0 : arr(0)'subtype := x"56";
  signal e1 : arr'element := x"78";
  signal w : std_logic_vector(7 downto 0) := x"a5";
  signal y : std_logic_vector(3 downto 0);
  signal z : std_logic_vector(3 downto 0) := (others => '1');
  signal i : integer := 0;
begin
  y <= w(integer range 3 downto 0);

  process (x01) is
  begin
    case x01 is
      when '0' => i <= 1;
      when '1' => i <= 2;
    end case;
  end process;

  process
    variable n : integer := 0;
  begin
    wait for 1 ns;
    assert x01 = '0' report "b01 left" severity failure;
    assert x10 = '1' report "b10 left" severity failure;
    assert xt report "true subtype starts true" severity failure;
    assert xbt = '1' report "bit subtype starts 1" severity failure;
    assert b01'left = '0' and b01'right = '1' report "b01 attr" severity failure;
    assert b10'left = '1' and b10'right = '0' and b10'high = '1' report "b10 attr" severity failure;
    assert not b10'ascending and b01'ascending report "ascending" severity failure;
    assert tb'left and tb'low report "tb attr" severity failure;
    assert i = 1 report "case over subrange" severity failure;
    case xt is
      when true => n := 1;
    end case;
    assert n = 1 report "case over boolean subrange" severity failure;
    assert mm(0, 0) = 1 and mm(1, 1) = 4 and mm(1, 0) = 3 report "two subtype indexes" severity failure;
    assert mm'length(1) = 2 and mm'length(2) = 2 report "lengths" severity failure;
    assert mbb(2, false) = 5 and mbb(3, true) = 8 report "boolean index subtype" severity failure;
    assert e0 = x"56" and e1 = x"78" report "element subtypes" severity failure;
    assert e0'length = 8 report "subtype length" severity failure;
    assert y = x"5" report "slice by subtype indication" severity failure;
    for q in work.k.s(0)'range loop
      z(q) <= '0';
    end loop;
    wait for 1 ns;
    assert z = "0000" report "loop over element range" severity failure;
    report "All Finished";
    std.env.finish;
  end process;
end architecture;
