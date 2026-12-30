-- DESCRIPTION: Verilator: VHDL range where a value is needed
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Only a choice may be a range, so parentheses around one do not make a value

entity t is
  port (d : in bit_vector(3 downto 0); q : out bit_vector(3 downto 0));
end entity;

architecture rtl of t is
begin
  q <= d and (3 downto 0);
end architecture;
