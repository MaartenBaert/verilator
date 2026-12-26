-- DESCRIPTION: Verilator: units, aliases, use clauses and generate alternative labels
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

library ieee;
use ieee.numeric_std.all;

package p is
  constant c : integer := 3;
  type res is range 0 to 100000
    units
      ohm;
      kohm = 1000 ohm;
    end units;
  type abc is (aa, bb, cc);
  function "=" (x, y : abc) return boolean;
  -- Not on abc, so `use work.p.abc` does not bring it
  function "+" (x, y : unsigned) return unsigned;
end package;

package body p is
  function "=" (x, y : abc) return boolean is
  begin
    return true;
  end function;
  function "+" (x, y : unsigned) return unsigned is
  begin
    return to_unsigned(99, x'length);
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;
use work.p.res;
use work.p.ohm;
use work.p.kohm;
use work.p.abc;

entity t is
  constant w : integer := 4;
  signal ev : integer := 9;
  alias eva is ev;
  group gt is (signal <>);
end entity;

architecture a of t is
  constant r : res := 2 kohm;
  constant n : integer := 3;
  type color is (red, green);
  alias verde is green[return color];
  alias slv is std_logic_vector;
  subtype nib is slv(3 downto 0);
  signal s1 : abc := aa;
  signal x : slv(3 downto 0) := "1010";
  signal y : nib := "0101";
  signal c1 : color := red;
  signal i1, i2, i3, i4, i5 : integer := 0;
  signal q : std_logic := '0';
  group g1 : gt (q, x);
  file f : text open write_mode is "/dev/null";
  signal u1 : unsigned(7 downto 0) := x"05";
  -- A declared name stays what it is, also when a unit is spelled like it
  constant ms : std_logic_vector(3 downto 0) := "0101";
  constant us : std_logic := '1';
  constant min : real := 2.5;
  -- A declaration without `open` reads
  file empty : text is "/dev/null";
begin
  i1 <= r / ohm;
  -- Outside the process that uses all of work.p
  assert u1 + u1 = 10 report "operator of another type" severity failure;

  g : if first : n = 3 generate
    i2 <= 1;
  end first;
  else second : generate
    i2 <= 2;
  end second;
  end generate g;

  g2 : case n generate
    when l1 : 0 =>
      i3 <= 1;
    end l1;
    when l2 : others =>
      i3 <= 2;
    end l2;
  end generate g2;

  p0 : process
    use work.p.all;
    group local is (variable <>);
    attribute k : string;
    variable v : integer := 0;
    attribute k of v : variable is "x";
  begin
    q <= '1' after 0 ns;
    wait for n * ns;
    assert now = 3 ns report "unit as a name" severity failure;
    wait for ns;
    assert now = 4 ns report "unit alone" severity failure;
    assert i1 = 2000 report "user unit" severity failure;
    assert r / kohm = 2 report "user unit kohm" severity failure;
    assert i2 = 1 and i3 = 2 report "alternative labels" severity failure;
    v := c + w;
    assert v = 7 report "use in a process" severity failure;
    assert eva = 9 report "entity alias" severity failure;
    c1 <= verde;
    wait for 1 ns;
    assert c1 = green report "alias of a literal" severity failure;
    assert x = "1010" and y = "0101" report "alias of a type" severity failure;
    -- `use work.p.abc` brings the literals and the package's own "="
    assert s1 = cc report "literals and operator of a used type" severity failure;
    assert ms = "0101" and us = '1' and min = 2.5 report "names like units" severity failure;
    assert endfile(empty) report "file without open" severity failure;
    report "All Finished";
    std.env.finish;
  end process;
end architecture;
