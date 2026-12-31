-- DESCRIPTION: Verilator: -G for the generics of a VHDL top
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package levels is
  type level is (low, mid, 'x');
end package levels;

library ieee;
use ieee.std_logic_1164.all;
use work.levels.all;

entity t is
  generic (
    a, Width : positive;
    r, whole : real;
    b : boolean;
    l : std_logic := '0';
    v : std_logic_vector(3 downto 0);
    s, quoted : string;
    e, c : level;
    n : integer range -8 to 7 := 0;
    u : std_logic_vector := "1";
    kept : natural := 5
  );
end entity t;

architecture sim of t is
  signal x : std_logic_vector(Width - 1 downto 0) := (others => l);
begin
  check : process
  begin
    wait for 1 ns;
    assert a = 3 and Width = 12 and x'length = 12 report "integers" severity failure;
    assert r = -2.5 and whole = 4.0 report "reals" severity failure;
    assert b report "boolean" severity failure;
    assert l = '1' and x(11) = '1' report "std_logic" severity failure;
    assert v = "1010" report "vector" severity failure;
    assert s = "abc" and quoted = "d e" and quoted'length = 3 report "strings" severity failure;
    assert e = mid and c = 'x' report "enumeration" severity failure;
    assert n = -8 report "negative integer" severity failure;
    assert u'length = 8 and u = x"5A" report "bounds from the value" severity failure;
    assert kept = 5 report "default" severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;
