-- DESCRIPTION: Verilator: VHDL static integers without a value that fits, wherever one is needed
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- One error for each line with "bad", whichever part of the frontend finds the value

package sized is
  generic (size : integer);
  function get return integer;
end;

package body sized is
  function get return integer is
  begin
    return size;
  end;
end;

package values is
  type integers is array (natural range <>) of integer;
  constant TOP : integers(0 to 1) := (1, integer'high);
  constant TICKS : integer := 5 sec / 1 ns;  -- bad
  constant LATER : integer;
end;

package body values is
  function quotient(a, b : time) return integer is
  begin
    return a / b;  -- bad
  end;
  constant LATER : integer := quotient(5 sec, 1 ns);
  function ratio(a, b : integer) return integer is
  begin
    return a / b;  -- bad
  end;
  constant NO_VALUE : integer := ratio(5, 0);
end;

entity leaf is
  generic (size : integer);
end;

architecture test of leaf is
begin
end;

library ieee;
use work.values.all;
use ieee.math_real.all;

entity t is
end;

architecture test of t is
  package too_long is new work.sized generic map (5 sec / 1 ns);  -- bad
  constant HIGHEST : integer := integer'high;
  constant REAL_ZERO : real := 0.0;
  constant LOWEST : integer := -2147483648;  -- fits
  constant CONVERTED : integer := integer(5 sec / 1 ns);  -- bad
  constant ROUNDED : integer := integer(5.0e9);  -- bad
  constant POSITION : integer := time'pos(1 ms);  -- bad
  constant NAMED : integer := HIGHEST + 1;  -- bad
  constant INDEXED : integer := TOP(1) + 1;  -- bad
  constant BETWEEN_OPERATORS : integer := (HIGHEST + 1) - 1;  -- bad
  constant NEGATED : integer := -LOWEST;  -- bad
  constant NO_REMAINDER : integer := 5 rem (TOP(0) - 1);  -- bad
  constant POSITIVE_SIZE : integer := abs LOWEST;  -- bad
  constant POWER : integer := TOP(1) ** 2;  -- bad
  constant VALUED : integer := integer'val(5 sec / 1 ns);  -- bad
  constant HUGE : real := real((10 sec / 1 fs) * (10 sec / 1 fs));  -- bad
  constant FROM_TEXT : integer := integer'value("4294967296");  -- bad
  constant QUALIFIED : integer := integer'(5 sec / 1 ns);  -- bad
  constant WIDE_NEGATED : real := real(-time'pos(time'low));  -- bad
  constant WIDE_POSITIVE : real := real(abs time'pos(time'low));  -- bad
  constant NOT_FINITE : real := 1.0 / 0.0;  -- bad
  constant TOO_LARGE : real := 2.0 * (1.0e200 * 1.0e200);  -- bad
  constant NO_LOGARITHM : real := log(REAL_ZERO);  -- bad
  signal vector : bit_vector(5 sec / 1 ns to 5 sec / 1 ns);  -- bad
  signal single : bit_vector(0 to 1);
begin
  quotient : entity work.leaf generic map (5 sec / 1 ns);  -- bad
  added : entity work.leaf generic map (size => TOP(1) + 1);  -- bad
  gen : for i in 5 sec / 1 ns to 5 sec / 1 ns generate  -- bad
  end generate;
  process
    variable sum : integer := 0;
  begin
    for i in 5 sec / 1 ns to 5 sec / 1 ns loop  -- bad
      sum := sum + 1;
    end loop;
    single(5 sec / 1 ns) <= '1';  -- bad
    sum := HIGHEST + 1;  -- bad
    wait;
  end process;
end;
