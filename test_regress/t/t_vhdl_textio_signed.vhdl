-- DESCRIPTION: Verilator: digits that a signed value has no place for are copies of its sign
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;

entity t is
end entity;

architecture test of t is
  signal errors : natural := 0;
begin
  process
    variable l : line;
    variable good : boolean;
    variable s : signed(5 downto 0);
    variable o : signed(4 downto 0);
    variable u : unsigned(5 downto 0);
    variable v : std_logic_vector(4 downto 0);

    procedure hex(digits : string; expected : boolean; value : integer := 0) is
    begin
      write(l, digits);
      hread(l, s, good);
      assert good = expected and (not good or s = value) report digits severity failure;
      deallocate(l);
    end procedure;
    procedure octal(digits : string; expected : boolean; value : integer := 0) is
    begin
      write(l, digits);
      oread(l, o, good);
      assert good = expected and (not good or o = value) report digits severity failure;
      deallocate(l);
    end procedure;
  begin
    hex("FF", true, -1);
    hex("E0", true, -32);
    hex("1F", true, 31);
    hex("00", true, 0);
    hex("3F", false);
    hex("20", false);
    hex("C0", false);
    hex("7F", false);
    octal("77", true, -1);
    octal("60", true, -16);
    octal("17", true, 15);
    octal("37", false);
    octal("40", false);
    -- The other types have zeros there
    write(l, string'("3F FF"));
    hread(l, u, good);
    assert good and u = 63 severity failure;
    hread(l, u, good);
    assert not good severity failure;
    deallocate(l);
    write(l, string'("37 77"));
    oread(l, v, good);
    assert good and v = "11111" severity failure;
    oread(l, v, good);
    assert not good severity failure;
    deallocate(l);
    -- What is written can be read
    s := "101010";
    hwrite(l, s);
    write(l, string'(" "));
    hread(l, s);
    assert s = "101010" severity failure;
    wait;
  end process;
end architecture;
