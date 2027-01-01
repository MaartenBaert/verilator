-- DESCRIPTION: Verilator: opening a file that is open, and a read for each name of a declaration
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
  file numbers : text open read_mode is "t_numbers.txt";

  impure function one return integer is
    variable l : line;
    variable n : integer;
  begin
    readline(numbers, l);
    read(l, n);
    return n;
  end function;

  constant a, b : integer := one;
  signal c, d : integer := one;
begin
  process
    constant e, f : integer := one;
    file again : text;
    variable status : file_open_status;
    variable l : line;
    variable n : integer;
  begin
    assert a = 1 and b = 2 and c = 3 and d = 4 and e = 5 and f = 6 severity failure;
    file_open(status, again, "t_numbers.txt");
    assert status = open_ok severity failure;
    readline(again, l);
    -- It stays open, and where it is
    file_open(status, again, "t_missing.txt");
    assert status = status_error and file_open_status'pos(status) = 1 severity failure;
    readline(again, l);
    read(l, n);
    assert n = 2 severity failure;
    file_close(again);
    file_open(status, again, "t_missing.txt");
    assert status = name_error severity failure;
    file_open(status, again, "t_numbers.txt");
    assert status = open_ok severity failure;
    readline(again, l);
    read(l, n);
    assert n = 1 severity failure;
    wait for 1 ns;
    file_open(again, "t_missing.txt");
    report "not here";
    wait;
  end process;
end architecture;
