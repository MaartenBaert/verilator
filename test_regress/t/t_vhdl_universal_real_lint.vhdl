-- DESCRIPTION: Verilator: VHDL warning for the implicit conversion of a universal real operation
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0


entity t is
end;

architecture test of t is
  constant legal : real := 2.0 * 3.0;
  constant explicit : real := real(2.0 * 3);
  constant compared : boolean := 2.0 * 3 = 6.0;
  constant once : real := -(2.0 * 3) + 1.0;
  constant twice : real := explicit * (2.0 * 3) + 1.0 / 2;
begin
end;
