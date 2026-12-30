-- DESCRIPTION: Verilator: VHDL a path that ends the simulation is no latch
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- An assertion that fails leaves the outputs as they are, but nothing runs after it

entity t is
  port (i, a : in integer range 0 to 15; b, c, d, e : out integer);
end entity;

architecture rtl of t is
  function f(x, y : integer) return integer is
  begin
    assert x /= 0 severity failure;
    return x + y;
  end function;
begin
  b <= f(i, a) when i /= 0 else a;
  with i select c <= a when 0, f(i, a) when others;
  process (all)
  begin
    if i /= 0 then d <= f(i, a); else d <= a; end if;
  end process;
  process (i, a)
  begin
    if i > 3 then
      assert a /= 1 severity failure;
      e <= i - a;
    else
      e <= a;
    end if;
  end process;
end architecture;
