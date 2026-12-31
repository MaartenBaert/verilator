-- DESCRIPTION: Verilator: a value outside the range of a subtype in a function that a process calls
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity t;

architecture sim of t is
  type level is (e0, e1, e2);
  subtype upper is level range e1 to e2;
  signal n : integer := 1;
  signal q : integer;
  function f (n : integer) return integer is
    variable x : upper := level'val(n);
  begin
    return level'pos(x);
  end function f;
begin
  p : process
  begin
    if n = 5 then
      q <= f(0);
    else
      q <= f(1);
    end if;
    wait for 1 ns;
    assert q = 1 severity failure;
    n <= 5;
    wait for 1 ns;
    if n = 5 then
      q <= f(0);
    end if;
    wait for 1 ns;
    report "not reached";
    std.env.finish;
    wait;
  end process p;
end architecture sim;
