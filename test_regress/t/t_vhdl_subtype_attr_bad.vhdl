-- DESCRIPTION: Verilator: VHDL attribute of a subtype of an object where a type is needed
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity;

architecture rtl of t is
  type array_t is array (natural range <>) of bit_vector(3 downto 0);
  signal m : array_t(0 to 1);
  signal s : m(0)'subtype'length;
begin
end architecture;
