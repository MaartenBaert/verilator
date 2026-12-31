-- DESCRIPTION: Verilator: names that may mean several things across the boundary of Verilog and VHDL
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity both is
  port (a : in bit);
end entity;
architecture rtl of both is
begin
end architecture;

entity same is
  port (a : in bit);
end entity;
architecture rtl of same is
begin
end architecture;

entity ext is
  port (a : in bit);
end entity;
architecture rtl of ext is
begin
end architecture;

entity \Ext\ is
  port (a : in bit);
end entity;
architecture rtl of \Ext\ is
begin
end architecture;

entity \Ext_only\ is
  port (a : in bit);
end entity;
architecture rtl of \Ext_only\ is
begin
end architecture;

entity two_ports is
  port (q, \Q\, a : in bit := '0');
end entity;
architecture rtl of two_ports is
begin
end architecture;

entity parent is
  port (a : in bit);
end entity;
architecture rtl of parent is
  component both is
    port (a : in bit);
  end component;
  component \Both\ is
    port (a : in bit);
  end component;
  for by_configuration : both use entity work.both;
begin
  bad : component both port map (a);
  by_entity : entity work.both port map (a);
  by_configuration : component both port map (a);
  by_text : component \Both\ port map (a);
end architecture;
