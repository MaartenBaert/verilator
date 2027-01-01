-- DESCRIPTION: Verilator: a memory file that is missing, too short or wrong ends the run
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use std.textio.all;

entity t is
end entity;

architecture test of t is
  type mem_t is array (0 to 1) of bit_vector(7 downto 0);

  impure function load return mem_t is
    file f : text open read_mode is "program.txt";
    variable l : line;
    variable r : mem_t;
  begin
    for i in mem_t'range loop
      readline(f, l);
      hread(l, r(i));
    end loop;
    return r;
  end function;

  signal mem : mem_t := load;
begin
  process
  begin
    wait for 1 ns;
    report to_string(mem(0)) & " " & to_string(mem(1));
    wait;
  end process;
end architecture;
