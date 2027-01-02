-- DESCRIPTION: Verilator: VHDL elements of a boolean_vector are booleans
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture sim of t is
  type own_t is array (natural range <>) of boolean;
  signal n : integer := 0;
  signal v : boolean_vector(1 to 4) := (others => false);
  signal o : own_t(1 to 4) := (others => false);
  signal a, b, c, d, e, f : boolean;

  function count(x : boolean_vector; more : boolean) return natural is
    variable r : natural := 0;
  begin
    for i in x'range loop
      if x(i) and (more or i > 2) then
        r := r + 1;
      end if;
    end loop;
    return r;
  end function;
begin
  process (all)
  begin
    a <= n > 3 and v(4);
    b <= v(n mod 4 + 1) or n = 2;
    c <= v(1) xor (n < 5);
    d <= (v(1) nand o(2)) and not (o(3) xnor v(3));
    e <= (v(1 to 2) and v(3 to 4)) = (n = 7, true);
    f <= v(2) = (n > 4);
  end process;

  process
    variable k : unsigned(3 downto 0);
    variable r : boolean;
  begin
    for i in 0 to 15 loop
      k := to_unsigned(i, 4);
      for j in v'range loop
        v(j) <= k(4 - j) = '1';
        o(j) <= k(j - 1) = '1';
      end loop;
      n <= i mod 9;
      wait for 1 ns;
      r := n > 2 and v(3);
      report integer'image(i) & " " & boolean'image(a) & " " & boolean'image(b) & " "
        & boolean'image(c) & " " & boolean'image(d) & " " & boolean'image(e) & " "
        & boolean'image(f) & " " & boolean'image(r) & " " & boolean'image(v(4)) & " "
        & integer'image(count(v, n > 3)) & " " & integer'image(boolean'pos(v(1)));
      assert v(4) = (i mod 2 = 1) and (v(1) or i < 8) severity failure;
    end loop;
    std.env.finish;
  end process;
end architecture;
