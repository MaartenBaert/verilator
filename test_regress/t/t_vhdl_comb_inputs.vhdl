-- DESCRIPTION: Verilator: VHDL process between an input port and a register
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (
    clk : in std_logic;
    d : in integer;
    q : out integer;
    q_direct : out integer;
    q_assigned : out integer;
    q_own : out integer;
    edges : out integer
  );
end entity;

architecture rtl of t is
  signal scaled, assigned : integer := 0;
  signal own : std_logic_vector(3 downto 0);
  signal nclk : std_logic := '0';
  signal count : integer := 0;
begin
  scale : process (all)
  begin
    scaled <= d * 10;
  end process;

  assigned <= d * 10;

  -- Reads what it drives itself
  chain : process (all)
  begin
    own(0) <= '1' when d = 2 else '0';
    for i in 1 to 3 loop
      own(i) <= own(i - 1);
    end loop;
  end process;

  process (clk)
  begin
    if rising_edge(clk) then
      q <= scaled;
      q_direct <= d;
      q_assigned <= assigned;
      q_own <= to_integer(unsigned(own));
    end if;
  end process;

  -- Drives a clock
  invert : process (all)
  begin
    nclk <= not clk;
  end process;

  process (nclk)
  begin
    if rising_edge(nclk) then
      count <= count + 1;
    end if;
  end process;

  edges <= count;
end architecture;
