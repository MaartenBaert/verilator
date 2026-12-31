-- DESCRIPTION: Verilator: bind to a module whose name two libraries have
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity observer is
  port (D : in bit; q : out bit);
end entity;

architecture rtl of observer is
begin
  q <= not d;
end architecture;
