-- DESCRIPTION: Verilator: names in a bind to a VHDL entity that may mean two things
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

entity Target is
  generic (n : natural := 1);
  port (clk : in std_logic);
end entity;

architecture rtl of Target is
  signal plain : std_logic := '1';
  signal \EXT\ : std_logic := '1';
begin
  Check : process (clk) begin
  end process;
end architecture;
