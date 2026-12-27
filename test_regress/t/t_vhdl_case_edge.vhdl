-- DESCRIPTION: Verilator: a case that selects by a stored edge
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (
    clk, d : in std_logic;
    q, r : out std_logic
  );
end entity;

architecture rtl of t is
begin
  chosen : process (clk)
    variable v : boolean;
  begin
    v := rising_edge(clk);
    case v is
      when true => q <= d;
      when false => null;
    end case;
  end process;

  other : process (clk)
    variable v : boolean;
  begin
    v := falling_edge(clk);
    case v is
      when false => null;
      when others => r <= d;
    end case;
  end process;
end architecture;
