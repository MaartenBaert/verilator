-- DESCRIPTION: Verilator: a case choice range or an array too large for the model
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is end entity;
architecture a of t is
  type table_t is array (0 to 65535, 0 to 65535) of bit;  -- Its width overflows an integer
  type part_t is array (0 to 127) of bit_vector(1048575 downto 0);
  type rec_t is record
    a, b, c, d, e, f, g, h : part_t;
    i, j, k, l, m, n, o, p : part_t;
    q, r, s, t, u, v, w, x : part_t;
    y, z, a1, b1, c1, d1, e1, f1 : part_t;
    last : bit;
  end record;
  signal m : integer := 7;
  signal k : integer := 0;
  signal whole : bit_vector(natural);  -- More elements than an integer counts
begin
  p : process (m)
    variable big : string(1 to 50331648);
  begin
    null;
  end process;
end architecture;
