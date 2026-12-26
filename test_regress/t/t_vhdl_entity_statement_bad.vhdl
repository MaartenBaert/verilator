-- DESCRIPTION: Verilator: VHDL statements that are not passive in an entity
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity t is
  port (o : out bit);
begin
  o <= '1';
  process
  begin
    o <= '0';
    wait;
  end process;
  b : block
  begin
  end block;
end entity;

architecture a of t is
begin
end architecture;
