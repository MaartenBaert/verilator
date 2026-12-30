-- DESCRIPTION: Verilator: VHDL static expressions that only the lowered code gives a value
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Wherever an integer has to be static, any static expression can give it, such as the position of
-- a character literal, or the value of a function that reads a vector.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;

entity t is
end;

architecture test of t is
  type e is ('x', 'y', z);
  type by_e is array (e) of integer;
  constant BITS : std_logic_vector(3 downto 0) := "0011";
  constant VALUES : by_e := (1, 2, 3);
  signal g1, g2, g3, g4 : unsigned(0 to 3) := "0000";
  signal b1, b2 : integer := 0;
begin
  a : for i in e'pos('y') to 2 generate
    g1(i) <= '1';
  end generate;
  b : for i in character'pos('A') to character'pos('B') generate
    g2(i - 65) <= '1';
  end generate;
  c : for i in to_integer(unsigned(BITS)) downto std_logic'pos('0') generate
    g3(i) <= '1';
  end generate;
  d : for i in boolean'pos(BITS(0) = '1') to 3 generate
    g4(i) <= '1';
  end generate;
  k : block
    generic (n : integer; m : integer := e'pos('y'));
    generic map (n => character'pos('a'));
  begin
    b1 <= n;
    b2 <= m;
  end block;
  process
    variable l : line;
    variable count : integer := 0;
  begin
    wait for 1 ns;
    assert g1 = "0110" and g2 = "1100" and g3 = "0011" and g4 = "0111" severity failure;
    assert b1 = 97 and b2 = 1 severity failure;
    for i in e'pos('y') to 2 loop
      count := count + i;
    end loop;
    assert count = 3 severity failure;
    assert VALUES('y') = 2 and VALUES(e'val(e'pos('x'))) = 1 severity failure;
    write(l, 5, right, character'pos('d') - 97);
    writeline(output, l);
    report "*-* All Finished *-*";
    wait;
  end process;
end;
