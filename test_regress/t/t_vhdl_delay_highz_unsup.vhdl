-- DESCRIPTION: Verilator: a delayed assignment of a VHDL variable that holds 'Z'
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A 'Z' that a variable holds is lost on the way to a delayed update

library ieee;
use ieee.std_logic_1164.all;

entity t is end entity;

architecture sim of t is
  signal en, s : std_logic;
begin
  process (en)
    variable v : std_logic;
  begin
    v := '1';
    if en = '1' then
      v := 'Z';
    end if;
    s <= v after 1 ns;
  end process;
end architecture;
