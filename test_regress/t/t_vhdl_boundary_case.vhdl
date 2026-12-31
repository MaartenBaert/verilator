-- DESCRIPTION: Verilator: names in another case across the boundary of Verilog and VHDL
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

entity \Ext-Q\ is
  port (\In-1\ : in std_logic; \Q\ : out std_logic; Plain : out std_logic);
end entity;

architecture rtl of \Ext-Q\ is
begin
  \Q\ <= \In-1\;
  Plain <= not \In-1\;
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
begin
  u : component VMOD generic map (width => 4) port map (DATAIN => a, \Data-Out\ => q);
end architecture;
