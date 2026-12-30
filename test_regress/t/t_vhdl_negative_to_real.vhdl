-- DESCRIPTION: Verilator: VHDL negative integer converted to real during elaboration
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0


entity t is
end;

architecture test of t is
  function converted(d : integer) return real is
  begin
    return 1.0 + real(d);
  end;
  function power(d : integer) return real is
  begin
    return 2.0 ** d;
  end;
  function scaled(d : time) return time is
  begin
    return d * (-1.5);
  end;
  -- Known when the design is elaborated
  constant c : real := converted(-4);
  constant p : real := power(-1);
  constant s : time := scaled(-(2 ns));
  constant bits : integer := integer(converted(-4)) + 8;
  signal v : bit_vector(1 to bits);
  -- Only known at run time
  signal n : integer := -4;
  signal d : time := -(2 ns);
begin
  process
  begin
    wait for 1 ns;
    assert c = -3.0 and p = 0.5 and s = 3 ns and v'length = 5 severity failure;
    assert converted(n) = -3.0 and power(n) = 0.0625 and scaled(d) = 3 ns severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end;
