-- DESCRIPTION: Verilator: edge functions of numeric_bit
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.numeric_bit.all;

entity t is
end entity;

architecture sim of t is
  signal clk : bit := '0';
  signal up, down : natural := 0;
begin
  process (clk)
  begin
    if rising_edge(s => clk) then
      up <= up + 1;
    end if;
    if ieee.numeric_bit.falling_edge(s => clk) then
      down <= down + 1;
    end if;
  end process;

  process
  begin
    for i in 1 to 3 loop
      clk <= '1' after 1 ns, '0' after 2 ns;
      wait for 3 ns;
    end loop;
    clk <= '1' after 1 ns;
    wait for 3 ns;
    assert up = 4 and down = 3 severity failure;
    report "done";
    std.env.finish;
  end process;
end architecture;
