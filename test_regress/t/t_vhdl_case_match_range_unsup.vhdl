-- DESCRIPTION: Verilator: VHDL ranges as choices of a matching case
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (s : in std_logic; o : out std_logic);
end entity;

architecture a of t is
begin
  process (s)
  begin
    case? s is
      when '0' to '1' => o <= '1';
      when others => o <= '0';
    end case?;
  end process;
end architecture;
