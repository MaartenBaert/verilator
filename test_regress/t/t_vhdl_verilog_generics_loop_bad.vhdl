-- DESCRIPTION: Verilator: VHDL and Verilog instantiate each other without an end
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity down is
  generic (n : integer);
  port (q : out bit);
end entity down;

architecture rtl of down is
  component up is
    generic (n : integer);
    port (q : out bit);
  end component;
begin
  u : up generic map (n => n + 1) port map (q => q);
end architecture rtl;
