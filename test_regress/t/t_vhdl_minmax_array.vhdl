-- DESCRIPTION: Verilator: maximum and minimum of an array
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- GHDL confirms all but the two slices, on which it has an internal error; NVC confirms all

library ieee;
use ieee.std_logic_1164.all;

entity t is end entity;

architecture rtl of t is
  type ints_t is array (natural range <>) of integer;
  type reals_t is array (0 to 2) of real;
  type color_t is (red, green, blue);
  type colors_t is array (1 to 2) of color_t;
  subtype small_t is integer range -5 to 9;
  type smalls_t is array (natural range <>) of small_t;
  constant size_c : integer := maximum(ints_t'(3, 7, 5));
  constant gain_c : real := minimum(1.5, 0.5);
  signal bus_s : std_logic_vector(size_c downto 0) := x"A0";
  signal x : ints_t(0 to 6) := (4, -9, 2, 8, 0, 8, 1);
  signal r : reals_t := (0.5, -2.5, 1.0);
  signal c : colors_t := (green, red);
  signal none : smalls_t(1 to 0);
  signal hi, lo : integer;
begin
  hi <= maximum(x);
  lo <= minimum(x);
  process
    variable s : string(1 to 4) := "vhdl";
  begin
    wait for 1 ns;
    assert hi = 8 and lo = -9 and maximum(x(0 to 2)) = 4 severity failure;
    assert maximum(bus_s) = '1' and minimum(bus_s) = '0' severity failure;
    assert maximum(r) = 1.0 and minimum(r) = -2.5 and gain_c = 0.5 severity failure;
    assert maximum(c) = green and minimum(c) = red severity failure;
    assert maximum(s) = 'v' and minimum(s) = 'd' severity failure;
    assert maximum(none) = -5 and minimum(none) = 9 severity failure;
    x(2) <= 100;
    x(1) <= 3;
    r(2) <= -7.0;
    c(2) <= blue;
    wait for 1 ns;
    assert hi = 100 and lo = 0 and minimum(x(4 to 6)) = 0 severity failure;
    assert maximum(r) = 0.5 and minimum(r) = -7.0 and maximum(c) = blue severity failure;
    std.env.finish;
    wait;
  end process;
end architecture;
