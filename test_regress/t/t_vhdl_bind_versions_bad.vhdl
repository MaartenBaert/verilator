-- DESCRIPTION: Verilator: a bind in a file from a library directory to an entity that has several modules
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity leaf is
  generic (n : integer := 1);
  port (a : in bit; q : out bit);
end entity leaf;

architecture first of leaf is
begin
  q <= a when n > 0 else '0';
end architecture first;

architecture last of leaf is
begin
  q <= not a when n > 0 else '0';
end architecture last;

entity unused is
  port (a : in bit);
end entity unused;

architecture rtl of unused is
begin
end architecture rtl;

entity sub is
  port (a : in bit; q, r : out bit);
end entity sub;

architecture rtl of sub is
begin
  u0 : entity work.leaf port map (a, q);
  u1 : entity work.leaf generic map (n => 2) port map (a, r);
end architecture rtl;
