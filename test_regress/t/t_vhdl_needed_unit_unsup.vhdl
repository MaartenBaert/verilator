-- DESCRIPTION: Verilator: constructs that are not supported, in units that the top needs
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity t;

architecture rtl of t is
begin
  u : entity work.middle;
end architecture rtl;

entity middle is
end entity middle;

architecture rtl of middle is
  alias c is work.low.c;
begin
end architecture rtl;

package low is
  constant c : natural := 4;
  type ptr is access integer;
end package low;
