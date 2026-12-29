-- DESCRIPTION: Verilator: choices without values
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Each process below has an illegal choice list (IEEE 1076-2008 10.9, 10.5.4);

entity t is
  port (i : in integer range 0 to 3; b : in bit; y, z : out bit; o : out bit_vector(0 to 1));
end entity;

architecture rtl of t is
  subtype none_t is integer range 3 to 0;
  constant N : integer := 5;
begin
  process (all) begin
    case i is  -- No choice holds a value
      when 3 to 0 | none_t => y <= '1';
    end case;
    case i is  -- The value 3 is left out
      when 0 to 2 => y <= '1';
      when 3 downto 4 => y <= '0';
    end case;
  end process;
  with b select z <= '1' when '1' to '0';
  g : case N generate
    when 1 to 4 =>
      o(0) <= b;
    when 6 to 5 =>
      o(1) <= b;
  end generate;
end architecture;
