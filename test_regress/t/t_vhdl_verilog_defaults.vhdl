-- DESCRIPTION: Verilator: VHDL entity with its defaults in Verilog and other values in VHDL
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity value is
  generic (g : natural := 5);
  port (q : out std_logic_vector(7 downto 0));
end entity;
architecture rtl of value is
begin
  q <= std_logic_vector(to_unsigned(g, 8));
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity late is
  generic (g : natural := 4);
  port (q : out std_logic_vector(7 downto 0));
end entity;
architecture rtl of late is
begin
  u : entity work.value generic map (g => g) port map (q => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity only_here is
  generic (g : natural := 9);
  port (q : out std_logic_vector(7 downto 0));
end entity;
architecture rtl of only_here is
begin
  u : entity work.value generic map (g => g) port map (q => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity only_there is
  generic (g : natural := 2);
  port (q : out std_logic_vector(7 downto 0));
end entity;
architecture rtl of only_there is
begin
  u : entity work.value generic map (g => g) port map (q => q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t_wrap is
  port (q : out std_logic_vector(7 downto 0));
end entity;
architecture rtl of t_wrap is
  component t_lib_leaf is
    port (q : out std_logic_vector(7 downto 0));
  end component;
  signal x, y, z : std_logic_vector(7 downto 0);
begin
  u1 : entity work.value generic map (g => 7) port map (q => x);
  u2 : entity work.only_there generic map (g => 3) port map (q => y);
  u3 : component t_lib_leaf port map (q => z);
  q <= std_logic_vector(unsigned(x) + unsigned(y) + unsigned(z));
end architecture;
