-- DESCRIPTION: Verilator: choices of another type
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Each process below has an illegal choice list (IEEE 1076-2008 10.9, 10.5.4);

entity t is
  port (i : in integer range 0 to 3; y : out bit);
end entity;

architecture rtl of t is
  type e is (a, c);
  subtype sub_t is e range a to c;
begin
  process (all) begin
    case i is
      when e range a to c => y <= '1';
      when sub_t => y <= '1';
      when integer range a to c => y <= '1';
      when others => y <= '0';
    end case;
  end process;
end architecture;
