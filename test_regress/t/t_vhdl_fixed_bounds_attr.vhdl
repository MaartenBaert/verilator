-- DESCRIPTION: Verilator: VHDL fixed-point results with bounds from attributes of fields and elements
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The bounds of a fixed-point result are static if they are attributes of a record field or an
-- array element, as the bounds of these are.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use ieee.fixed_pkg.all;

entity t is
end entity;

architecture a of t is
  type rec_t is record
    f : sfixed(5 downto -3);
    u : ufixed(4 downto -2);
  end record;
  type fixeds_t is array (0 to 1) of sfixed(5 downto -3);
  type recs_t is array (0 to 1) of rec_t;
  signal r : rec_t;
  signal e : fixeds_t;
  signal rs : recs_t;

  function next_up(n : integer) return integer is
  begin
    return n + 1;
  end function;
begin
  process
    variable v : signed(8 downto 0);
    variable expected : sfixed(5 downto -3);
  begin
    for n in -20 to 20 loop
      v := to_signed(n * 11, 9);
      r.f <= to_sfixed(std_logic_vector(v), 5, -3);
      wait for 1 ns;
      e <= (others => r.f);
      rs <= (others => r);
      wait for 1 ns;
      expected := to_sfixed(v, 5, -3);
      assert to_sfixed(v, r.f'high, r.f'low) = expected severity failure;
      assert to_sfixed(v, e(1)'high, e(1)'low) = expected severity failure;
      assert to_sfixed(v, rs(0).f'left, rs(0).f'right) = expected severity failure;
      assert to_sfixed(v, r.f'length - 4, minimum(r.f'low, 0)) = expected severity failure;
      assert to_sfixed(v, next_up(r.u'high), e(0)'low) = expected severity failure;
      expected := resize(r.f * r.f, 5, -3);
      assert resize(r.f * e(1), r.f'high, r.f'low) = expected severity failure;
      assert resize(e(0) * rs(1).f, e(0)'high, rs(1).f'low) = expected severity failure;
      assert to_slv(to_ufixed(unsigned(v(6 downto 0)), r.u'high, r.u'low))
             = to_slv(to_ufixed(unsigned(v(6 downto 0)), 4, -2)) severity failure;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
