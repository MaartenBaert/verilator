-- DESCRIPTION: Verilator: components of VHDL that do not fit a Verilog module
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (a : in std_logic; y : out std_logic);
end;

architecture rtl of t is
  -- Ports 'b' and 'c' are missing, the module has a default for 'd', and nothing drives 'x'
  component leaf is
    port (a : in std_logic; x : in std_logic; y : out std_logic);
  end component;
  component twice is
    port (a : in std_logic);
  end component;
  component \TWICE\ is
    port (a : in std_logic);
  end component;
  component ports is
    port (p : in std_logic);
  end component;
  component nowhere is
    port (a : in std_logic);
  end component;
begin
  u_leaf : leaf port map (a, a, y);
  u_twice : twice port map (a);
  u_exact : \TWICE\ port map (a);
  u_ports : ports port map (a);
  u_nowhere : nowhere port map (a);
end;
