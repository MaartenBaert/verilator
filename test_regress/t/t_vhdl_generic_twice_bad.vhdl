-- DESCRIPTION: Verilator: VHDL generic associated by position and by name
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity s is
  generic (n : integer := 0);
end entity;

architecture a of s is
begin
end architecture;

entity t is
end entity;

architecture a of t is
begin
  x : entity work.s generic map (1, n => 2);
end architecture;
