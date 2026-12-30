-- DESCRIPTION: Verilator: VHDL block header with an invalid generic association
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The values of the associations of a block

entity t is
end entity t;

architecture rtl of t is
  signal w4 : bit_vector(3 downto 0);
begin
  -- A port must have the length of its actual
  b6: block is
    port (i : in bit_vector(0 to 2));
    port map (i => w4);
  begin
  end block b6;
end architecture rtl;
