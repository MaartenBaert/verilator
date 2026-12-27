-- DESCRIPTION: Verilator: integer times time, and a qualified real as an actual
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0


entity t is end entity;

architecture rtl of t is
  function minutes(k : integer) return integer is
  begin
    return (k * 1 min) / 2 min;
  end function;
  function seconds(k : integer) return integer is
  begin
    return (1 min * k) / 1 sec;
  end function;
  function tenths(r : real) return integer is
  begin
    return integer(r * 10.0);
  end function;
begin
  process
    variable k : integer := 0;
  begin
    while k < 100 loop
      assert minutes(k) = k / 2 severity failure;
      assert seconds(k) = 60 * k severity failure;
      assert tenths(real'(real(k) + 0.5)) = 10 * k + 5 severity failure;
      k := k + 1;
    end loop;
    assert minutes(8) = 4 severity failure;
    assert tenths(real'(2.7)) = 27 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
