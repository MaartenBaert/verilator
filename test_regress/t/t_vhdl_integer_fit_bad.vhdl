-- DESCRIPTION: Verilator: VHDL constant that does not fit an integer
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end;

architecture test of t is
  constant QUOTIENT : integer := 5 sec / 1 ns;
  constant POSITION : integer := time'pos(1 ms);
  constant SUM : integer := 2147483647 + 1;
  constant FITS : integer := (5 sec / 1 us) - 1;
begin
end;
