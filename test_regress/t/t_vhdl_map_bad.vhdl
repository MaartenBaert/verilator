-- DESCRIPTION: Verilator: VHDL maps that associate a formal wrongly
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package gp is
  generic (x, y : natural := 0);
  constant v : natural := x;
end package;
package gp1 is new work.gp generic map (3, x => 7);
package gp2 is new work.gp generic map (3, 4, 5);

package gq is
  generic (g : integer);
end package;
package gq1 is new work.gq generic map (g => open);

entity leaf is
  generic (a : natural := 1);
  port (p : in bit_vector(1 downto 0); q : in bit := '0');
end entity;

architecture sim of leaf is
begin
end architecture;

library ieee;

entity t is
end entity;

architecture sim of t is
  signal b : bit;
  signal v : bit_vector(1 downto 0);
  signal clk : bit;
begin
  u1 : entity work.leaf port map (v, p => v);
  u2 : entity work.leaf port map (p => v, p(0) => b);
  u3 : entity work.leaf port map (p(0) => b, p(1) => b, q => b, q => b);
  u4 : entity work.leaf generic map (1, 2) port map (v);
  u5 : entity work.leaf port map (v, b, b);
  blk : block
    port (i, j : in bit);
    port map (b, i => b);
  begin
  end block;
  process (clk)
  begin
    if ieee.numeric_bit.rising_edge(value => clk) then
    end if;
  end process;
end architecture;
