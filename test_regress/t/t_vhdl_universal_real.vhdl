-- DESCRIPTION: Verilator: VHDL implicit conversion of the result of a universal real operation
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0


-- The standard only converts literals and attributes implicitly (IEEE 1076-2008 9.3.6), but other
-- simulators also take `r := 2.0 * 3`. The mixed operators are those of 9.5.

entity t is
end;

architecture test of t is
  type volt is range 0.0 to 100.0;
  type reals is array (0 to 1) of real;
  type rec is record a : integer; b : real; end record;
  constant c : real := 2.0 * 3;
  constant v : volt := 2.0 * 3;
  constant r : rec := (1, 2.0 / 4);
  constant list : reals := (1.0, 3 * 2.0);
  constant ranged : real range 0.0 to 2.0 * 5 := 3.0;
  signal x : real := 1.5;
  function negative(d : integer) return real is begin return 2.0 * (-3); end;
  constant k : real := negative(0);  -- Evaluated during elaboration
  function f(a : real) return real is begin return a; end;
  -- The one for integer does not fit
  function g(a : real) return integer is begin return 1; end;
  function g(a : integer) return integer is begin return 2; end;
begin
  process
    variable a : real := 5.0 / 2;
    variable d : time;
  begin
    assert c = 6.0 and v = 6.0 and r.b = 0.5 and list(1) = 6.0 and ranged = 3.0 severity failure;
    assert a = 2.5 severity failure;
    a := 2.0 * 3 + 1.0;
    assert a = 7.0 severity failure;
    a := -(2.0 * 3);
    assert a = -6.0 severity failure;
    a := abs (-2.0 / 4) + (2.0 * 3) ** 2;
    assert a = 36.5 severity failure;
    a := 2.0 * reals'length + x;
    assert a = 5.5 severity failure;
    assert f(2.0 * 3 * 2) = 12.0 and g(2.0 * 3) = 1 severity failure;
    assert x < 2.0 * 3 and x * (2.0 * (-3)) = -9.0 severity failure;
    a := 0.0;
    if x < 2.0 * 3 then a := 1.0; end if;
    assert a = 1.0 severity failure;
    d := (2.0 / 4) * 3 ns;
    assert d = 1.5 ns severity failure;
    assert k = -6.0 severity failure;
    -- Legal, without a warning
    assert real(2.0 * 3) = 6.0 and 2.0 * 3 = 6.0 and f(2.0 * 3.0) = 6.0 severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end;
