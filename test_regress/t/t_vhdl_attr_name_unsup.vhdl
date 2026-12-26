-- DESCRIPTION: Verilator: attributes whose value depends on the instance, and aliases of predefined functions
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity leaf is
  port (io : inout std_logic);
end entity;

architecture rtl of leaf is
  signal s : std_logic := '0';
  signal d : std_logic;
  constant path_c : string := s'path_name;
begin
  d <= s;
  process
  begin
    d <= '1';
    io <= '1';
    wait for 1 ns;
    assert d'driving_value = '1';
    assert io'driving_value = '1';
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture rtl of t is
  signal io, clk, q : std_logic;
  alias edge is rising_edge [std_ulogic return boolean];
begin
  u : entity work.leaf port map (io => io);
  process
    variable v : integer;
  begin
    report v'path_name;
    wait;
  end process;
  process (clk)
  begin
    if edge(clk) then
      q <= '1';
    end if;
  end process;
end architecture;
