-- DESCRIPTION: Verilator: index after the last character of a VHDL string
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- There is room for more characters, but the string does not have them.

entity t is
end entity;

architecture sim of t is
  type ints_t is array (natural range <>) of integer;
  constant PLACES : ints_t := (1, 2, 3, 11, 12, 0);

  signal n : integer := 42;
  signal place : integer;

  procedure look(s : string; i : integer) is
  begin
    if s(i) = '4' then
      report "4 at " & integer'image(i);
    end if;
    report s(i to i + 1);
  end procedure;
begin
  process
  begin
    for i in PLACES'range loop
      place <= PLACES(i);
      wait for 1 ns;
      look(integer'image(n), place);
      look("ab" & integer'image(n), place);
    end loop;
    std.env.finish;
    wait;
  end process;
end architecture;
