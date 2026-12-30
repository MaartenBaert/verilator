-- DESCRIPTION: Verilator: VHDL defaults of signals that several may drive, refused
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A driver that keeps its value starts with the default, which would have to be stored with it

library ieee;
use ieee.std_logic_1164.all;

entity sub is
  port (clk : in std_logic;
        en : in std_logic;
        d : in std_logic;
        q : inout std_logic := '1');  -- Refused: a register
end;

architecture a of sub is
begin
  process (clk)
  begin
    if rising_edge(clk) then
      if en = '1' then q <= d; else q <= 'Z'; end if;
    end if;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;

package levels is
  constant idle : std_logic := 'H';
end;

library ieee;
use ieee.std_logic_1164.all;
use work.levels.all;

entity reader is
  port (io : inout std_logic := 'H';  -- Refused: a pull in VHDL, but not here
        named : inout std_logic := idle;  -- Refused
        driven : inout std_logic := 'H';  -- Good, only the default of a driver
        input : in std_logic := 'H');  -- Good, no driver
end;

architecture a of reader is
begin
  driven <= input when io = '1' else 'Z';
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (clk : in std_logic;
        en : in std_logic;
        d : in std_logic);
end;

architecture a of t is
  signal q : std_logic;
  signal reg : std_logic := '1';  -- Refused
  signal reg_low : std_logic := '0';  -- Good, a released bit reads as '0' too
  signal reg_pull : std_logic := '0';  -- Refused, a released bit reads as '1'
  signal reg_high_z : std_logic := 'Z';  -- Good
  signal latch : std_logic := '1';  -- Refused
  signal waits : std_logic := '1';  -- Refused
  signal comb : std_logic := '1';  -- Good
  signal part : std_logic_vector(1 downto 0) := "11";  -- Refused, nothing drives part(1)
begin
  u_reader : entity work.reader port map (open, open, comb);
  u_sub : entity work.sub port map (clk, en, d, q);

  process (clk)
  begin
    if rising_edge(clk) then
      if en = '1' then
        reg <= d;
        reg_low <= d;
        reg_pull <= d;
        reg_high_z <= d;
      else
        reg <= 'Z';
        reg_low <= 'Z';
        reg_pull <= 'Z';
        reg_high_z <= 'Z';
      end if;
    end if;
  end process;
  reg_pull <= 'H';

  process (all)
  begin
    if clk = '1' then
      if en = '1' then latch <= d; else latch <= 'Z'; end if;
    end if;
  end process;

  process
  begin
    wait until rising_edge(clk);
    waits <= 'Z';
    wait until rising_edge(clk);
    waits <= d;
  end process;

  comb <= d when en = '1' else 'Z';
  part(0) <= d when en = '1' else 'Z';
end;
