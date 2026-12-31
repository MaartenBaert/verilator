-- DESCRIPTION: Verilator: VHDL legal readings go before a conversion of a universal real operation
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0


-- A reading of `2.0 * 3` that the standard allows wins, and there is no warning

package pk is
  type reals is array (0 to 1) of real;
  function "*"(a : real; b : integer) return bit;
  function "*"(a : real; b : integer) return reals;
  function "??"(a : real) return boolean;
  function f(a : bit) return bit_vector;
  function f(a : real) return bit_vector;
  function g(a : bit) return bit;
  function g(a : real) return boolean;
end;

package body pk is
  function "*"(a : real; b : integer) return bit is begin return '1'; end;
  function "*"(a : real; b : integer) return reals is begin return (1.0, 2.0); end;
  function "??"(a : real) return boolean is begin return false; end;
  function f(a : bit) return bit_vector is begin return "11"; end;
  function f(a : real) return bit_vector is begin return "00"; end;
  function g(a : bit) return bit is begin return '1'; end;
  function g(a : real) return boolean is begin return false; end;
end;

use work.pk.all;

entity t is
end;

architecture test of t is
  constant c : reals := (0 to 1 => 2.0 * 3);
begin
  process
    variable taken : boolean := false;
  begin
    if 2.0 * 3 then taken := true; end if;
    assert taken severity failure;
    taken := false;
    if g(2.0 * 3) then taken := true; end if;
    assert taken severity failure;
    assert c(0) = 1.0 and c(1) = 2.0 severity failure;
    assert f(2.0 * 3)(0 to 0) = "1" severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end;
