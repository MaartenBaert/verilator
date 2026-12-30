-- DESCRIPTION: Verilator: Strings in VHDL arrays of more than one dimension
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A string is right for the last dimension only, and has values of the element type

entity t is
end entity;

architecture rtl of t is
  type bits_t is array (natural range <>, natural range <>) of bit;
  type cube_t is array (0 to 1, 0 to 1, 0 to 1) of bit;
  type ints_t is array (0 to 1, 0 to 1) of integer;
  type bools_t is array (0 to 1, 0 to 1) of boolean;
  signal good : bits_t(0 to 1, 0 to 1) := ("01", b"10");
  signal positional : bits_t(0 to 1, 0 to 1) := ("01", "0Q");
  signal by_name : bits_t(0 to 1, 0 to 1) := (0 => "01", 1 => "1Z");
  signal by_range : bits_t(0 to 1, 0 to 1) := (0 to 1 => "1Y");
  signal rest : bits_t(0 to 1, 0 to 1) := (others => "ab");
  signal cube : cube_t := ("01", ("01", "10"));
  signal ints : ints_t := ("01", (1, 2));
  signal bools : bools_t := (others => "10");
begin
end architecture;
