-- DESCRIPTION: Verilator: binds that name constants of an entity of which Verilog sets the generics
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity sub is
  generic (width : positive := 2);
end entity;

architecture rtl of sub is
  constant limit : natural := width * 2;
  signal value : bit_vector(7 downto 0) := (others => '0');
begin
end architecture;

entity only_verilog is
  generic (width : positive := 2);
end entity;

architecture rtl of only_verilog is
  constant limit : natural := width * 2;
  signal value : bit_vector(7 downto 0) := (others => '0');
begin
end architecture;
