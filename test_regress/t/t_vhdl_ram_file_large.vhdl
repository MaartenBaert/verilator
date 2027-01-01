-- DESCRIPTION: Verilator: a large memory is loaded from a file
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
  constant words_c : natural := 2 ** 17;
  type mem_t is array (natural range <>) of std_logic_vector(31 downto 0);

  impure function load(name : string; words : natural) return mem_t is
    file f : text open read_mode is name;
    variable l : line;
    variable r : mem_t(0 to words - 1);
  begin
    for i in r'range loop
      readline(f, l);
      hread(l, r(i));
    end loop;
    assert endfile(f) report "more words" severity failure;
    return r;
  end function;

  signal mem : mem_t(0 to words_c - 1) := load("large.txt", words_c);
begin
  process
  begin
    wait for 1 ns;
    for i in mem'range loop
      assert mem(i) = std_logic_vector(to_unsigned(i * 7919, 32)) severity failure;
    end loop;
    wait;
  end process;
end architecture;
