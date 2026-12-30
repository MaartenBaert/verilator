-- DESCRIPTION: Verilator: VHDL universal real operation where no conversion is possible
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0


entity t is
end;

architecture test of t is
  constant n : integer := 3;
  constant typed : real := 2.0 * n;
  constant sum : real := 2.0 + 3;
  constant quotient : real := 4 / 2.0;
  constant int : integer := 2.0 * 3;
begin
end;
