-- DESCRIPTION: Verilator: the bounds and the characters of a line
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
begin
  process
    variable l : line;
    variable forward, backward : natural := 0;
    variable text_v : string(1 to 3);
  begin
    for i in l'range loop
      assert false report "an empty line" severity failure;
    end loop;
    write(l, string'("abc"));
    assert l'length = 3 and l'left = 1 and l'right = 3 severity failure;
    assert l'low = 1 and l'high = 3 severity failure;
    for i in l'range loop
      forward := forward * 10 + i;
      text_v(i) := l(i);
    end loop;
    for i in l'reverse_range loop
      backward := backward * 10 + i;
    end loop;
    assert forward = 123 and backward = 321 and text_v = "abc" severity failure;
    read(l, text_v(1));
    assert l'length = 2 and l(1) = 'b' and l(l'right) = 'c' severity failure;
    wait;
  end process;
end architecture;
