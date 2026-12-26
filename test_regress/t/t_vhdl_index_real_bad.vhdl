-- DESCRIPTION: Verilator: VHDL real value as an array index
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- An index must be of the index type of the array
entity t is
  port (o, o2, o3, o4 : out bit);
end entity t;

architecture rtl of t is
  signal v : bit_vector(0 to 3);
  type color_t is (red, green);
  type arr_t is array (color_t) of bit;
  signal a : arr_t;
  signal b : boolean;
  signal r : real range 0.0 to 3.0 := 1.0;
begin
  o <= v(r);
  o2 <= v(b);
  o3 <= v(red);
  o4 <= a(0);
end architecture rtl;
