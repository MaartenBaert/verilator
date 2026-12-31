-- DESCRIPTION: Verilator: values of generics and constants outside the range of their subtype
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity sub is
  generic (
    a : positive := 0;
    b : integer range 0 to 3 := 7
  );
  port (y : out bit);
end entity sub;

architecture rtl of sub is
  constant c : positive := 0;
  constant d : integer range 0 to 3 := 9;
begin
  y <= '1' when a > 2 and b > 1 and c > 1 and d > 2 else '0';
end architecture rtl;

entity t is
  port (y, z : out bit);
end entity t;

architecture rtl of t is
begin
  u : entity work.sub generic map (a => -5, b => 4) port map (y => y);
  v : entity work.sub port map (y => z);
end architecture rtl;
