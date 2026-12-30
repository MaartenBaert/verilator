-- DESCRIPTION: Verilator: VHDL quotient of times that does not fit an integer, when it runs
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end;

architecture test of t is
  signal long : time := 5 sec;
  signal short : time := 1 us;
begin
  process
    variable count : integer;
  begin
    wait for 1 ns;
    count := long / short;
    assert count = 5000000 severity failure;
    short <= 1 ns;
    wait for 1 ns;
    count := long / short;
    report "not reached";
    wait;
  end process;
end;
