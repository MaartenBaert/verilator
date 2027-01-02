-- DESCRIPTION: Verilator: VHDL message that ends the simulation before a loop would run forever
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2027 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture a of t is
  signal x : natural := 20;
  signal d : natural := 3;
  signal a, b, q : natural := 0;
  signal e, f, z : natural := 0;
begin
  b <= a + 1;
  process (all)
    variable r, n : natural;
  begin
    r := x;
    n := 0;
    assert d /= 0 report "division by zero" severity failure;
    while r >= d loop
      r := r - d;
      n := n + 1;
    end loop;
    a <= n;
    q <= b;
  end process;
  -- What ends the simulation after the loop does not join its parts
  f <= e + 1;
  process (all)
    variable n : natural;
  begin
    n := 0;
    while n * n < x loop
      n := n + 1;
    end loop;
    e <= n;
    case f is
      when 0 to 99 => z <= f + 1;
      when others => report "too large" severity failure;
    end case;
  end process;
  process
  begin
    wait for 1 ns;
    report "values " & integer'image(a) & " " & integer'image(q) & " " & integer'image(z);
    d <= 0;
    wait for 1 ns;
    report "too late";
    std.env.finish;
  end process;
end architecture;
