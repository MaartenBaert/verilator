-- DESCRIPTION: Verilator: generics of a component of VHDL that a Verilog module cannot have
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (d : in std_logic_vector(7 downto 0));
end;

architecture rtl of t is
  -- Not a parameter, one of two, and a local one
  component leaf is
    generic (w : natural := 7; other : integer := 1; depth : natural := 1; l : natural := 1);
    port (d : in std_logic_vector(w downto 0));
  end component;
begin
  u : leaf port map (d);
end;
