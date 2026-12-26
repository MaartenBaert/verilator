-- DESCRIPTION: Verilator: VHDL inout ports of integer, boolean and bit_vector
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- V3 makes such a port a net, whose type has to be four-state

library ieee; use ieee.std_logic_1164.all;
entity cntr is port (clk : in std_logic; c : inout integer := 0; e : inout boolean;
u : inout bit_vector(3 downto 0)); end entity;
architecture a of cntr is begin
  process (clk) begin if rising_edge(clk) then c <= c + 1; e <= not e;
  u <= u(2 downto 0) & not u(3); end if; end process;
end architecture;
library ieee; use ieee.std_logic_1164.all;
entity t is end entity;
architecture a of t is signal clk : std_logic := '0'; signal c : integer := 0; signal e : boolean;
signal u : bit_vector(3 downto 0);
begin
  d : entity work.cntr port map (clk, c, e, u);
  process begin
    for i in 1 to 3 loop clk <= '1'; wait for 1 ns; clk <= '0'; wait for 1 ns; end loop;
    assert c = 3 and e and u = "0111" report integer'image(c) severity failure;
    wait;
  end process;
end architecture;
