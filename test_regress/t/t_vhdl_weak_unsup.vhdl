-- DESCRIPTION: Verilator: VHDL 'H' that no pull can model
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- An 'H' reads as '1' where a condition or a process gives it, so it would win from a '0' of
-- another driver

library ieee; use ieee.std_logic_1164.all;
entity od is port (d : in std_logic; sda : inout std_logic); end entity;
architecture a of od is
begin
  sda <= '0' when d = '0' else 'H';  -- Refused
end architecture;

library ieee; use ieee.std_logic_1164.all;
entity t is end entity;
architecture a of t is
  constant PULL : std_logic := 'H';
  signal x, y : std_logic := '1';
  signal sda, named, by_process, selected, alone, low : std_logic;
  signal elements : std_logic_vector(3 downto 0);
begin
  u1 : entity work.od port map (x, sda);
  u2 : entity work.od port map (y, sda);
  named <= x;
  named <= PULL;  -- Refused
  by_process <= x;
  process begin
    by_process <= 'H';  -- Refused
    wait;
  end process;
  selected <= 'Z';
  with x select selected <=
    'H' when '1',  -- Refused
    '0' when others;
  -- The only driver
  alone <= 'H' when x = '1' else '0';
  elements(0) <= 'H' when x = '1' else '0';
  elements(3 downto 1) <= "010";
  -- A '0' loses from any other value too
  low <= 'L' when x = '1' else '1';
  low <= y;
end architecture;
