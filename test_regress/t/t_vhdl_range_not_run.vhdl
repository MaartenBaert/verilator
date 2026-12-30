-- DESCRIPTION: Verilator: VHDL range errors in code that does not run
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Either operand of a condition can tell that the code does not run

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture a of t is
  signal x : std_logic_vector(3 downto 0) := "1111";
  signal y, z : std_logic_vector(3 downto 0);
begin
  process (all)
  begin
    y <= (others => '0');
    z <= (others => '0');
    for i in x'reverse_range loop
      if i > 0 and x(i) = '1' then
        y(i downto i - 1) <= "10";
      end if;
      if x(i) = '1' and i < 3 then
        z(i + 1 downto i) <= "01";
      end if;
      if not (x(i) = '0' or i = 0) then
        z(i downto i - 1) <= x(i) & '1';
      end if;
    end loop;
  end process;

  process
  begin
    wait for 1 ns;
    assert y = "1000" severity failure;
    assert z = "1111" severity failure;
    x <= "0100";
    wait for 1 ns;
    assert y = "0100" severity failure;
    assert z = "0110" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
