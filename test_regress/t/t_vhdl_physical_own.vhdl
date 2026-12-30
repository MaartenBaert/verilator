-- DESCRIPTION: Verilator: units of physical types with the names of others
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package u1 is
  type len is range 0 to 100000
    units
      um;
      mm = 1000 um;
      ns = 7 um;
    end units;
  constant k : natural := 3 ns / 1 um;
end package;

package u2 is
  type len is range 0 to 100000
    units
      mm;
      cm = 10 mm;
    end units;
  constant k : natural := 3 cm / 1 mm;
  alias tenth is cm;
end package;

package u3 is
  constant k : natural := 3 us / 1 ns;
end package;

entity t is
end entity;

architecture sim of t is
  use work.u1.len, work.u1.um, work.u1.mm;
  constant a : natural := len'(2 mm) / um;
  constant b : natural := (5 * work.u1.ns) / work.u1.um;
  constant c : natural := 5 std.standard.us / std.standard.ns;
  signal n : natural := 4;
begin
  process
    variable l : len := 3 work.u1.ns;
    variable t : time;
  begin
    assert work.u1.k = 21 and work.u2.k = 30 and work.u3.k = 3000 severity failure;
    assert a = 2000 and b = 35 and c = 5000 severity failure;
    l := n * work.u1.ns + 1 mm;
    assert l = 1028 um severity failure;
    assert len'value("2 ns") = 14 um and time'value("2 ns") = 2000 ps severity failure;
    assert work.u2.len'pos(2 work.u2.tenth) = 20 severity failure;
    t := 2 std.standard.ns;
    wait for t;
    assert now = 2000 ps severity failure;
    report "done";
    std.env.finish;
  end process;
end architecture;
