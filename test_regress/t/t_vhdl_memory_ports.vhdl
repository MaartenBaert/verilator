-- DESCRIPTION: Verilator: wide output ports with constant values
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (
    clk : in std_logic;
    d : in std_logic_vector(4095 downto 0);
    zeros, one, gated : out std_logic_vector(4095 downto 0);
    reg : buffer std_logic_vector(4095 downto 0) := (others => '1')
  );
end entity;

architecture rtl of t is
  constant mask_c : std_logic_vector(4095 downto 0) := (4095 => '0', others => '1');
begin
  zeros <= (others => '0');
  one <= (7 => '1', others => '0');

  process (clk)
  begin
    if rising_edge(clk) then
      if d(0) = '1' then
        reg <= (others => '0');
      else
        reg <= d;
      end if;
    end if;
  end process;

  process (clk, d)
  begin
    if clk = '1' then
      gated <= (others => '0');
    else
      gated <= d xor mask_c;
    end if;
  end process;
end architecture;
