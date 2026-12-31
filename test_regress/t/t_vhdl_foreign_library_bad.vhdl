-- DESCRIPTION: Verilator: VHDL components that several Verilog modules of libraries may fit
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (a : in std_logic; q, r : out std_logic);
end;

architecture test of t is
  component Two_Names is
    port (a : in std_logic; q : out std_logic);
  end component;
  component in_both is
    port (a : in std_logic; q : out std_logic);
  end component;
begin
  u_names : Two_Names port map (a, q);
  u_both : in_both port map (a, r);
end;
