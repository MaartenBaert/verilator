-- DESCRIPTION: Verilator: a syntax error and a needed unit are reported also with a top
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity unused is
end entity unused;

architecture rtl of unused is
begin
  x <= ;
end architecture rtl;

entity t is
end entity t;

architecture rtl of t is
begin
end architecture rtl;
