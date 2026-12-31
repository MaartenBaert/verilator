-- DESCRIPTION: Verilator: an index constraint on an element that is not an array
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package gp is
  generic (type e_t);
  type rec_t is record
    f : e_t;
    b : bit;
  end record;
  subtype sub_t is rec_t(f(3 downto 0));  -- Whatever the type stands for
end package;

entity t is end entity;
architecture a of t is
  package ip is new work.gp generic map (e_t => bit_vector);
  type rec_t is record
    f : integer;
    v : bit_vector;
  end record;
  type outer_t is record
    r : rec_t;
  end record;
  type arr_t is array (0 to 1) of integer;
  type vec_t is array (natural range <>) of bit_vector;
  signal also_good : vec_t(0 to 1)(1 to 2);
  signal good : outer_t(r(v(3 downto 0)));
  signal scalar : rec_t(f(3 downto 0), v(3 downto 0));
  signal left_open : rec_t(f(open), v(3 downto 0));
  signal inner : outer_t(r(f(1 to 2), v(1 to 2)));
  signal no_record : rec_t(v(x(1 to 2)));
  signal element : arr_t(open)(3 downto 0);
begin
end architecture;
