-- DESCRIPTION: Verilator: VHDL clock through a process that stays event-driven
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (clk : in std_logic; en : in std_logic; d : in std_logic; q : out std_logic);
end;

architecture a of t is
  signal gated, inverted, noted, sampled : std_logic;
begin
  process (all)  -- Warns: a report has events, and logic has none
  begin
    gated <= clk and en;
    if en = '1' then report "enabled"; end if;
  end process;
  inverted <= not gated;

  process (all)  -- Good, no clock
  begin
    noted <= d;
    report "data";
  end process;

  process (clk)
  begin
    if rising_edge(clk) then sampled <= noted; end if;
  end process;

  process (inverted)
  begin
    if falling_edge(inverted) then q <= sampled; end if;
  end process;
end;
