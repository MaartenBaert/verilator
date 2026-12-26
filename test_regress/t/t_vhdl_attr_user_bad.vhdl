-- DESCRIPTION: Verilator: wrong uses of user-defined attributes
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity;

architecture rtl of t is
  attribute width : integer;
  attribute enabled : boolean;
  signal a, b : bit;
  signal n : integer;
  attribute width of a : signal is "4";
  attribute enabled of a : signal is 1;
  attribute enabled of n : signal is true;
begin
  n <= b'width when a'enabled else 0;
end architecture;
