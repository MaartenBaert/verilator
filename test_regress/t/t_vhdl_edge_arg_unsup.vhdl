-- DESCRIPTION: Verilator: a rising_edge argument that is not a name has no model
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- rising_edge takes a signal name, and an event needs a process to run on it.

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (o : out bit; i : in std_logic_vector(3 downto 0); n : in integer);
end entity t;

architecture rtl of t is
  signal early : boolean := i(0)'event;
begin
  dynamic : process (i, n) begin
    if rising_edge(i(n)) then o <= '1'; end if;
  end process;
  p : process
    variable clk : std_logic_vector(1 downto 0);
  begin
    if rising_edge(clk(0)) then o <= '1'; end if;
    o <= '1';
    wait;
  end process p;
end architecture rtl;
