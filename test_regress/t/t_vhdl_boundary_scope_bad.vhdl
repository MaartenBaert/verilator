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

entity no_objects is
  generic (width : positive := 4);
  port (a : in bit);
  signal early : bit;
end entity;

architecture rtl of no_objects is
  type state is (idle, busy);
  type two is record
    x, y : bit;
  end record;
  constant limit : bit := '0';
  constant pair : two := ('0', '1');
  signal value : bit;
  alias seen : bit is value;
begin
  work : value <= a;
  early <= a;
  many : for i in 0 to 1 generate
    inner : entity work.leaf port map (a);
  end generate;
  Unit : entity work.leaf port map (a);
  \UNIT\ : entity work.leaf port map (a);
end architecture;
