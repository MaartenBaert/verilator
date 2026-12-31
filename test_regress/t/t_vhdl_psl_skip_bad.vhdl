-- DESCRIPTION: Verilator: assertions of VHDL are not taken for PSL
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity other is
end entity other;

architecture rtl of other is
begin
  property p is always true;
  assert p;
end architecture rtl;

entity t is
  port (a : in bit);
end entity t;

architecture rtl of t is
  signal b : bit;
begin
  assert p;
  assert rose(a) report "->";
  assume (a);
  property : cover port map (a);
end architecture rtl;
