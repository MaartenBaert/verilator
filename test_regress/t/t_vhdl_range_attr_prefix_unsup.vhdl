-- DESCRIPTION: Verilator: VHDL 'range of a prefix that has none
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The bounds of 'range come from the prefix, and a loop parameter has none
entity t is
  port (o : out bit);
end entity t;

architecture rtl of t is
  signal w, x : bit_vector(0 to 1);
begin
  process (all)
  begin
    for k in 0 to 1 loop
      x(k'range) <= w;
    end loop;
  end process;
  o <= w(0);
end architecture rtl;
