-- DESCRIPTION: Verilator: VHDL nested operations that use an operand more than once
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Without a temporary, the code grows exponentially with the depth

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use ieee.fixed_pkg.all;

entity t is
end entity;

architecture a of t is
  signal i : integer := 0;
  signal f : sfixed(5 downto -3) := (others => '0');
  signal m, h, b : integer;
  signal r, g : sfixed(5 downto -3);

  function mods(v : integer) return integer is
    variable z : integer := v;
  begin
    for k in 0 to 11 loop
      z := (z - 50 * k) mod (100 - k);
    end loop;
    return z;
  end function;
begin
  m <= ((((((((((((i - 0)
       mod 100 - 50) mod 99 - 100) mod 98 - 150)
       mod 97 - 200) mod 96 - 250) mod 95 - 300)
       mod 94 - 350) mod 93 - 400) mod 92 - 450)
       mod 91 - 500) mod 90 - 550) mod 89;
  h <= maximum(57, abs (maximum(50, abs (maximum(43, abs (maximum(36, minimum(i, maximum(29, abs (maximum(22, abs (maximum(15, abs (maximum(8, minimum(i, maximum(1, abs (maximum(-6, abs (maximum(-13, abs (maximum(-20, minimum(i, i - 3))
       - 3)) - 3)) - 3)) - 3))
       - 3)) - 3)) - 3)) - 3))
       - 3)) - 3)) - 3));
  r <= resize(resize(resize(resize(resize(resize(resize(resize(resize(resize(resize(resize(f, 5, -3),
       5, -3), 5, -3),
       5, -3), 5, -3),
       5, -3), 5, -3),
       5, -3), 5, -3),
       5, -3), 5, -3),
       5, -3);

  process
    variable z : integer;
  begin
    for k in -20 to 20 loop
      i <= k * 37;
      f <= to_sfixed(real(k) * 0.375, 5, -3);
      wait for 1 ns;
      assert m = mods(i) severity failure;
      z := i;
      for j in 0 to 11 loop
        if j mod 4 = 0 then
          z := maximum(j * 7 - 20, minimum(i, z - 3));
        else
          z := maximum(j * 7 - 20, abs (z - 3));
        end if;
      end loop;
      assert h = z severity failure;
      assert r = f severity failure;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
