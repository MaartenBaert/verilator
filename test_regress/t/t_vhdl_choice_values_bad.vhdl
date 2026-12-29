-- DESCRIPTION: Verilator: bad lists of choices
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Each process below has an illegal choice list (IEEE 1076-2008 10.9, 10.5.4);

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (i : in integer range 0 to 3; b : in bit; y, z : out bit; o : out bit_vector(0 to 8));
end entity;

architecture rtl of t is
  subtype none_t is integer range 3 to 0;
  constant N : integer := 5;
  constant M : integer range 0 to 2 := 1;
  constant X : std_logic := 'X';
  constant HIGH_Z : std_logic := 'Z';
  type letters is (a, c, d);
  constant L : letters range c to d := c;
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
  overlap : case N generate
    when 1 to 5 =>
      o(2) <= b;
    when 2 =>
      o(3) <= b;
    when others =>
      o(4) <= b;
  end generate;
  incomplete : case M generate
    when 1 =>
      o(5) <= b;
  end generate;
  metavalue : case X generate
    when 'X' =>
      o(6) <= b;
    when others =>
      o(6) <= not b;
  end generate;
  missing : case L generate  -- d
    when a | c =>
      o(7) <= b;
  end generate;
  twice : case HIGH_Z generate
    when 'Z' =>
      o(8) <= b;
    when HIGH_Z =>
      o(8) <= not b;
    when others =>
      null_block : block begin end block;
  end generate;
end architecture;
