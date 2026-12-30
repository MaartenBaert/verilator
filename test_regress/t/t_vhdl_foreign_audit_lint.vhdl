-- DESCRIPTION: Verilator: the audit of VHDL that instantiates Verilog
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (clk : in std_logic; y, z : out std_logic_vector(3 downto 0));
end;

architecture rtl of t is
  component divider is
    port (clk : in std_logic; half, rst : out std_logic; q : out std_logic_vector(3 downto 0));
  end component;
  signal half, rst, never, half2 : std_logic;
  signal q, q2 : std_logic_vector(3 downto 0);
begin
  -- One message for both instances. What they drive is a clock like any other.
  u : divider port map (clk, half, rst, q);
  v : divider port map (half, half2, open, q2);
  process (half, rst)
  begin
    if rst = '1' then
      y <= "0000";
    elsif rising_edge(half) then
      y <= q;
    end if;
  end process;
  process (never)
  begin
    if rising_edge(never) then
      z <= q2;
    end if;
  end process;
end;
