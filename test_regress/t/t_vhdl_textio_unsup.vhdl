-- DESCRIPTION: Verilator: std.textio forms outside the supported subset are refused
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use std.textio.all;

entity t is
end entity t;

architecture sim of t is
  subtype pair is string(1 to 2);
begin
  process
    file data : text open read_mode is "t/t_vhdl_textio_read.dat";
    variable l : line;
    variable r : real;
    variable c : string(1 to 4);
    variable n : natural;
    variable i : integer;
  begin
    readline(data, l);
    read(l, r);
    sread(l, c, n);
    l(1) := 'x';
    write(l, i, right, i);
    write(l, pair'(":" & integer'image(i)));
    wait;
  end process;
end architecture sim;
