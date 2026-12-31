-- DESCRIPTION: Verilator: warning for names in another case across the boundary of Verilog and VHDL
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

entity SubUnit is
  port (DataIn : in std_logic_vector(3 downto 0); DataOut : out std_logic_vector(3 downto 0));
end entity;

architecture rtl of SubUnit is
  signal Hidden : std_logic;
begin
  Hidden <= DataIn(0);
  DataOut <= not DataIn;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity wrap is
  port (A : in std_logic_vector(3 downto 0); q : out std_logic_vector(3 downto 0));
end entity;

architecture rtl of wrap is
  component vmod is
    generic (WIDTH : integer);
    port (datain : in std_logic_vector(3 downto 0); \Data-Out\ : out std_logic_vector(3 downto 0));
  end component;
  component vgood is
    port (a : in std_logic);
  end component;
  signal n : std_logic_vector(3 downto 0);
begin
  u : component VMOD generic map (width => 4) port map (DATAIN => a, \Data-Out\ => q);
  u2 : component VMOD generic map (width => 4) port map (DATAIN => a, \Data-Out\ => n);
  u3 : component VGOOD port map (A => a(0));  -- Only the declaration counts
end architecture;
