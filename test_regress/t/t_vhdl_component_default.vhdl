-- DESCRIPTION: Verilator: VHDL component with an order and defaults of its own
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- An instance associates the ports and generics of the component, not those of the entity
-- (IEEE 1076-2008 7.3.3)

package cp is
  constant k : integer := 11;
  type ia is array (0 to 0) of integer;
  constant cfg : ia := (others => 5);
  constant n : integer := cfg(0) + 32;
  component s is generic (g : integer := n; h : integer := k; w : natural := 3);
  port (y : out integer; z : out integer; x : in integer := k + 1); end component;
end package;
entity s is
  generic (h : integer; w : natural := 2; g : integer := 1);
  port (x : in integer := 9; y, z : out integer);
end entity;
architecture a of s is begin y <= g + 100 * h; z <= x + 1000 * w; end architecture;
use work.cp.all;
entity t is end entity;
architecture a of t is
  signal y1, y2, y3, z1, z2, z3, y4, z4 : integer;
  constant k : integer := 77;
begin
  u1 : s port map (y1, z1);
  u2 : s generic map (5) port map (y2, z2, 4);
  u3 : s generic map (w => 1, h => 2) port map (z => z3, y => y3, x => open);
  b : block
    component s is generic (h : integer := k; g : integer := 7); port (x : in integer;
    y, z : out integer); end component;
  begin
    u4 : s port map (8, y4, z4);
  end block;
  process begin
    wait for 1 ns;
    assert y1 = 1137 report integer'image(y1) severity failure;
    assert z1 = 3012 report integer'image(z1) severity failure;
    assert y2 = 1105 report integer'image(y2) severity failure;
    assert z2 = 3004 report integer'image(z2) severity failure;
    assert y3 = 237 report integer'image(y3) severity failure;
    assert z3 = 1012 report integer'image(z3) severity failure;
    assert y4 = 7707 report integer'image(y4) severity failure;
    assert z4 = 2008 report integer'image(z4) severity failure;
    wait;
  end process;
end architecture;
