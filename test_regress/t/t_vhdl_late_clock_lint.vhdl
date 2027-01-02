-- DESCRIPTION: Verilator: VHDL clock through a process that stays event-driven
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity path is
  port (i : in std_logic; o : out std_logic);
end;

architecture a of path is
begin
  o <= i;
end;

library ieee;
use ieee.std_logic_1164.all;

entity pin is
  port (io : inout std_logic := 'Z'; o : out std_logic);
end;

architecture a of pin is
begin
  o <= io;
end;

library ieee;
use ieee.std_logic_1164.all;
use std.textio.all;

entity t is
  port (clk : in std_logic; en : in std_logic; d : in std_logic; q, r : out std_logic);
end;

architecture a of t is
  signal gated, inverted, noted, sampled, taken : std_logic;
  file notes : text open write_mode is "t_vhdl_late_clock_lint.txt";
  signal route, behind, pins : std_logic_vector(1 downto 0);
begin
  process (all)  -- Warns: what writes to a file has events, and logic has none
  begin
    gated <= clk and en;
    if en = '1' then write(notes, "enabled"); end if;
  end process;
  inverted <= not gated;

  process (all)  -- Good, no clock, though it shares a signal and an entity with one
  begin
    route(0) <= d;
    write(notes, "data");
  end process;
  route(1) <= clk;
  u_data : entity work.path port map (route(0), behind(0));
  u_clock : entity work.path port map (route(1), behind(1));
  noted <= behind(0);

  process (behind(1))
  begin
    if rising_edge(behind(1)) then sampled <= noted; end if;
  end process;

  process (inverted)
  begin
    if falling_edge(inverted) then q <= sampled; end if;
  end process;

  process (all)  -- Warns: an inout port takes the clock to the entity
  begin
    pins(0) <= clk;
    write(notes, "clock");
  end process;
  pins(1) <= '0';
  u_pin : entity work.pin port map (pins(0), taken);
  process (taken)
  begin
    if rising_edge(taken) then r <= sampled; end if;
  end process;
end;
