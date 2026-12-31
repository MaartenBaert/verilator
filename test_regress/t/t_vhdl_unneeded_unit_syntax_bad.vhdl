-- DESCRIPTION: Verilator: syntax errors in units after one that is not supported
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package p1 is
  type ptr is access integer;
end package p1;

package p2 is
  constant c : integer := ;
end package p2;

entity t is
end entity t;

architecture rtl of t is
begin
end architecture rtl;
