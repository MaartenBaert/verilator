-- DESCRIPTION: Verilator: VHDL real constants from functions with a body to run
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package calc is
  function sum (x : integer) return real;
  function steps (x : real; n : integer) return real;
end package calc;
package body calc is
  function sum (x : integer) return real is
    variable acc : real := 0.0;
  begin
    for i in 1 to x loop
      acc := acc + 1.5;
    end loop;
    return acc;
  end function;
  function steps (x : real; n : integer) return real is
    variable a : real := x;
  begin
    for i in 1 to n loop
      if a > 10.0 then
        a := a / 4.0;
      elsif i = 2 then
        a := a - 0.25;
      else
        a := a * 3.0;
      end if;
    end loop;
    return a;
  end function;
end package body calc;

use work.calc.all;
package pk is
  constant R : real := sum(3);
  constant S : real := steps(R, 4);
  constant K : integer := integer(sum(5) * 100.0);
end package pk;

use work.pk.all;
use work.calc.all;
entity t is
end entity t;
architecture sim of t is
  type list_t is array (0 to 2) of real;
  function table return list_t is
    variable v : list_t;
  begin
    for i in v'range loop
      v(i) := sum(i + 1) * 2.0;
    end loop;
    return v;
  end function;
  constant L : list_t := table;
begin
  process is
  begin
    assert R = 4.5 severity failure;
    assert S = 2.53125 severity failure;
    assert K = 750 severity failure;
    assert steps(sum(2), 3) = 26.25 severity failure;
    assert L(0) = 3.0 and L(1) = 6.0 and L(2) = 9.0 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture sim;
