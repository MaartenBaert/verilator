-- DESCRIPTION: Verilator: VHDL metavalue choice diagnostic
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A selector fixed at elaboration keeps the value it was written with, which the
-- two-state model cannot tell apart from the others (GHDL and nvc accept both
-- statements). The frontend must report them rather than pick the wrong one.

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (
    y : out std_logic;
    z : out std_logic
  );
end entity;

architecture rtl of t is
  constant cx : std_logic := 'X';
  constant cl : std_logic := 'L';
begin
  process
  begin
    case cx is
      when 'X'    => y <= '1';
      when others => y <= '0';
    end case;

    case cl is
      when '0'    => z <= '1';
      when 'L'    => z <= '0';
      when others => z <= '0';
    end case;
    wait;
  end process;
end architecture;
