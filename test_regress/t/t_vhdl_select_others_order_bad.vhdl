-- DESCRIPTION: Verilator: VHDL others that is not the last selected choice
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity t is
end entity;

architecture a of t is
  signal i, j : integer := 0;
begin
  with i select j <= 1 when others, 2 when 0;
end architecture;
