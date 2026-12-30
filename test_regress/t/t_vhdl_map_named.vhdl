-- DESCRIPTION: Verilator: VHDL maps with positional and named associations
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package gp is
  generic (x, y, z : natural := 0);
  constant v : natural := 100 * x + 10 * y + z;
end package;
package gp1 is new work.gp generic map (3, z => 7, y => 5);
package gp2 is new work.gp generic map (3, z => 7);
package gp3 is new work.gp generic map (3, open, 4);

package gn is
  constant n : natural := 77;
end package;

library ieee;
use ieee.std_logic_1164.all;

entity leaf is
  generic (a : natural; b : natural := 8; c : natural := 9; d : string := "de");
  port (p : in natural; q : in natural := 5; r : in std_logic := '1'; y : out natural);
end entity;

architecture sim of leaf is
begin
  y <= p + 10 * q + 100 * a + 1000 * b + 10000 * c + 100000 * d'length
       when r = '1' else 0;
end architecture;

entity cg is
  generic (n : natural := 1; m : natural := 2);
  port (y : out natural);
end entity;

architecture sim of cg is
begin
  y <= n + 1000 * m;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture sim of t is
  -- The order is not the one of the entity
  component leaf is
    generic (b : natural := 6; a : natural := 2; c : natural := 1; d : string := "def");
    port (y : out natural; q : in natural := 3; r : in std_logic := '1'; p : in natural);
  end component;
  component other is
    generic (m : natural := 4; n : natural := 5);
    port (y : out natural);
  end component;
  signal y1, y2, y3, y4, y5, y6, y7 : natural;
  signal one : std_logic := '1';
begin
  e : entity work.leaf generic map (3, d => "abcd", c => 5) port map (1, r => one, y => y1);
  c : leaf generic map (4, c => 7) port map (y2, p => 2);
  f : entity work.leaf generic map (3, open, 4) port map (2, open, y => y3);

  b : block
    generic (l, m, n : natural := 2);
    generic map (7, n => 5);
    port (i : in natural; j : in natural; o : out natural);
    port map (y1, o => y4, j => y3);
  begin
    o <= l * 100 + m * 10 + n when i /= 0 and j /= 0 else 0;
  end block;

  g1 : other generic map (11, n => 12) port map (y5);
  g2 : other generic map (13) port map (y6);
  g3 : other generic map (n => 14) port map (y7);

  process
  begin
    wait for 1 ns;
    assert work.gp1.v = 357 and work.gp2.v = 307 and work.gp3.v = 304 severity failure;
    assert y1 = 1 + 50 + 300 + 8000 + 50000 + 400000 severity failure;
    assert y2 = 2 + 30 + 200 + 4000 + 70000 + 300000 severity failure;
    assert y3 = 2 + 50 + 300 + 8000 + 40000 + 200000 severity failure;
    assert y4 = 725 severity failure;
    -- The generics of the component in the map of the configuration
    assert y5 = 11 + 23 * 1000 severity failure;
    assert y6 = 5 + 77 * 1000 severity failure;
    assert y7 = 8 + 14 * 1000 severity failure;
    report "done";
    std.env.finish;
  end process;
end architecture;

configuration cfg of t is
  for sim
    for g1 : other use entity work.cg generic map (n => m, m => n + m); end for;
    for g2 : other use entity work.cg generic map (n, work.gn.n); end for;
    for g3 : other use entity work.cg generic map (m => n, n => m * 2); end for;
  end for;
end configuration;
