-- DESCRIPTION: Verilator: a parenthesis that stays open behind an unsupported construct
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
  port (q : out bit);
end entity t;

architecture first of t is
begin
  q <= '1';
end architecture first;

package unused is
  type p is access integer;
  constant c : integer := (3;
end package unused;

architecture last of t is
begin
  q <= '0';
end architecture last;
