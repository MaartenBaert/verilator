-- DESCRIPTION: Verilator: a generic as a case choice, an assignment to a generic
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity unused is
  generic (c : bit_vector);
end entity;

architecture a of unused is
  signal s : bit_vector(3 downto 0);
begin
  c <= s;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is
  generic (g : std_logic_vector(1 downto 0) := "11");
end entity;

architecture a of t is
  signal x : std_logic_vector(1 downto 0);
  signal y : bit;
begin
  process (x) begin
    case x is
      when g => y <= '1';
      when others => y <= '0';
    end case;
  end process;
end architecture;
