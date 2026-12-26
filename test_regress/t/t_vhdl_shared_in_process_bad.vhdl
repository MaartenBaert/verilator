-- DESCRIPTION: Verilator: VHDL shared variable declared in a process
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity t is
end entity;

architecture a of t is
begin
  process
    shared variable x : integer;
  begin
    wait;
  end process;
end architecture;
