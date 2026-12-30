-- DESCRIPTION: Verilator: a predefined matching operator of arrays of different lengths
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (a : in std_logic_vector(3 downto 0); b : in std_logic_vector(1 downto 0); o : out std_logic);
end entity;

architecture test of t is
begin
  o <= a ?= b;  -- An error in simulation
end architecture;
