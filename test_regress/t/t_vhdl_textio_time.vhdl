-- DESCRIPTION: Verilator: std.textio write of a time
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- std.textio writes a time as a decimal number of the unit, with the digits it needs. The
-- expected output is that of GHDL and NVC.

use std.textio.all;

entity t is end entity;

architecture sim of t is
  type times_t is array (natural range <>) of time;
  constant VALUES : times_t := (0 ns, 1 fs, 90 fs, 2500 ps, -7 ns, 1 sec / 3, 1 hr, 123456789 fs,
                                12 us, -1500 fs);
begin
  process
    variable l : line;
    variable d : time;
  begin
    wait for 2500 ps;
    write(l, now);
    writeline(output, l);
    for i in VALUES'range loop
      d := VALUES(i);
      write(l, d);
      write(l, string'(" | "));
      write(l, d, right, 12, ps);
      write(l, string'(" | "));
      write(l, d, left, 24, us);
      write(l, string'(" | "));
      write(l, d, right, 0, sec);
      write(l, string'(" | "));
      write(l, d, right, 0, fs);
      writeline(output, l);
    end loop;
    wait;
  end process;
end architecture;
