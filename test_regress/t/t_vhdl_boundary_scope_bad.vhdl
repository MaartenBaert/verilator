-- DESCRIPTION: Verilator: names that a scope has twice in different cases, or not at all
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity leaf is
  port (d : in bit);
end entity;

architecture rtl of leaf is
begin
end architecture;

entity exact is
  port (\d\ : in bit);
end entity;

architecture rtl of exact is
begin
end architecture;

entity target is
  port (q : out bit);
end entity;

architecture rtl of target is
  signal D, \d\ : bit;
begin
  q <= d or \d\;
end architecture;
