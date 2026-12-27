-- DESCRIPTION: Verilator: element of a very long run-time slice as a formal
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is end entity;

architecture rtl of t is
  function f(s : bit_vector; k : integer) return bit_vector is
  begin
    return s(s'left) & s(k) & s(s'low + 17000) & s(20000);
  end function;
begin
  process
    variable v : bit_vector(39999 downto 0);
    variable w : bit_vector(39 downto 0) := x"9D2C568013";
    variable i : integer := 0;
  begin
    for n in 0 to 999 loop
      w := w(37 downto 0) & (w(38) xor w(3)) & not w(39);
      v(40 * n + 39 downto 40 * n) := w;
    end loop;
    while i < 40 loop
      assert f(v(i + 29999 downto i), i + 18000)
             = v(i + 29999) & v(i + 18000) & v(i + 17000) & v(20000) severity failure;
      i := i + 3;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
