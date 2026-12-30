-- DESCRIPTION: Verilator: VHDL timing audit of an inout port on a part of a signal
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity cell is
  port (c, io : inout std_logic; en, d : in std_logic; q, r : out std_logic);
end;

architecture a of cell is
begin
  process (c)
  begin
    if rising_edge(c) then q <= d; end if;
  end process;
  io <= d when en = '1' else 'Z';
  r <= io;
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (clocks, pads : inout std_logic_vector(1 downto 0);
        en, d : in std_logic; q, r : out std_logic);
end;

-- Both directions of an inout port are no loop, and the clock is still the one of the top
architecture a of t is
  signal s : std_logic;
begin
  process (clocks(0))
  begin
    if rising_edge(clocks(0)) then s <= d; end if;
  end process;
  u : entity work.cell port map (clocks(0), pads(1), en, s, q, r);
end;
