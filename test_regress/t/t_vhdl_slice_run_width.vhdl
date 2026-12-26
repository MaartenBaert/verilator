-- DESCRIPTION: Verilator: assignment of slices whose width is only known at run time
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is end entity;

architecture rtl of t is
  type words_t is array (0 to 4) of std_logic_vector(3 downto 0);
  signal n : integer range 0 to 7 := 0;
  signal w : std_logic_vector(7 downto 0) := x"A5";
  signal v : std_logic_vector(7 downto 0);
  signal up : std_logic_vector(0 to 7) := x"3C";
  signal words, copy : words_t := (x"1", x"2", x"3", x"4", x"5");
begin
  mask : process (all)
  begin
    v <= (others => '0');
    v(n downto 0) <= w(n downto 0);
  end process;
  process
    variable a : std_logic_vector(7 downto 0);
    variable b : std_logic_vector(0 to 9);
    variable k : integer;
  begin
    wait for 1 ns;
    assert v = x"01" severity failure;
    n <= 5;
    wait for 1 ns;
    assert v = x"25" severity failure;
    n <= 7;
    k := 3;
    wait for 1 ns;
    assert v = x"A5" severity failure;
    -- The value is read before the target changes
    a := x"96";
    a(k + 3 downto 1) := a(n - 2 downto 0);
    assert a = x"AC" severity failure;
    a := x"96";
    a(n - 1 downto 0) := (a(n downto k - 2));
    assert a = x"CB" severity failure;
    -- Another position, and an ascending array
    b := (others => '1');
    b(k to n) := up(k - 1 to n - 1);
    assert b = "1111111011" severity failure;
    -- A null slice assigns nothing
    b(n to k) := up(n to k);
    assert b = "1111111011" severity failure;
    words(k - 2 to k) <= copy(k - 1 to k + 1);
    wait for 1 ns;
    assert words = (x"1", x"3", x"4", x"5", x"5") severity failure;
    std.env.finish;
    wait;
  end process;
end architecture;
