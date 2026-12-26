-- DESCRIPTION: Verilator: ascending, a field of a call and resize of an overloaded call
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package k is
  type r is record a, b : integer; end record;
  function g return r;
end package;

package body k is
  function g return r is
  begin
    return (7, 8);
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.k.all;

entity t is
end entity;

architecture a of t is
  function f return r is
  begin
    return (1, 2);
  end function;
  function h (n : integer) return r is
  begin
    return (n, n + 1);
  end function;
  function n4 (n : integer) return unsigned is
  begin
    return to_unsigned(n, 4);
  end function;
  function n4 (n : integer) return signed is
  begin
    return to_signed(n, 4);
  end function;
  signal v : std_logic_vector(7 downto 0);
  signal sa : std_logic := '1';
  signal u : unsigned(7 downto 0);
  signal s : signed(7 downto 0);
  signal bo, b2 : boolean;
  signal i, j : integer := 0;
begin
  bo <= v'ascending and sa = '1';
  b2 <= not v'ascending;
  i <= f.b;
  u <= resize(n4(13), 8);
  s <= resize(n4(-3), 8);

  process
  begin
    wait for 1 ns;
    assert not bo and b2 report "ascending" severity failure;
    assert i = 2 report "field of a call" severity failure;
    assert h(4).b = 5 report "field of a call with an actual" severity failure;
    assert work.k.g.a = 7 and g.b = 8 report "field of a package call" severity failure;
    assert u = 13 report "resize unsigned" severity failure;
    assert s = -3 report "resize signed" severity failure;
    report "All Finished";
    std.env.finish;
  end process;
end architecture;
