-- DESCRIPTION: Verilator: what elaboration needs cannot come from a file
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

use std.textio.all;

entity t is
end entity;

architecture test of t is
  impure function lines(name : string) return natural is
    file f : text open read_mode is name;
    variable l : line;
    variable n : natural := 0;
  begin
    while not endfile(f) loop
      readline(f, l);
      n := n + 1;
    end loop;
    return n;
  end function;

  constant count_c : natural := lines("program.txt");
  signal direct : bit_vector(lines("program.txt") downto 0);
  signal by_constant : bit_vector(count_c downto 0);
begin
  gen : if lines("program.txt") = 4 generate
  end generate;
end architecture;
