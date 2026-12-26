-- DESCRIPTION: Verilator: VHDL use clauses of something that does not exist
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package p is
  constant c : integer := 1;
end package;

use work.nopkg.all;
use work.p.noname;
use work.p.c;

entity child is
end entity;

architecture a of child is
begin
  g_false : if false generate
    -- Not reported: the package that was not found may declare it
    assert maybe;
  end generate;
end architecture;

-- A context clause does not apply to the next entity (IEEE 1076-2008 13.4)
use ieee.std_logic_1164.all;

entity second is
end entity;

architecture a of second is
  signal s : std_logic;
begin
end architecture;

library ieee, vendor;
use ieee.numeric_std.noname;
use ieee.nopkg.all;
use vendor.components.all;
-- Legal: which library a unit is in is not modelled
use vendor.p.all;
context work.nocontext;

entity t is
end entity;

architecture a of t is
begin
  g_false : if false generate
    u_child : entity work.child;
  end generate;
end architecture;
