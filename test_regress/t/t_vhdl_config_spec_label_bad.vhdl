-- DESCRIPTION: Verilator: VHDL configuration specification of a label that does not exist
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity s is
end entity;

architecture a of s is
begin
end architecture;

entity t is
end entity;

architecture a of t is
  component s is
  end component;
  for nothing : s use entity work.s(a);
begin
  x : s;
end architecture;
