-- DESCRIPTION: Verilator: VHDL operators that are not defined for their operands
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- No predefined or visible operator takes the operands of these expressions (IEEE 1076-2008 9.2).
library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (i, j : in integer; b : in boolean; sl : in std_logic);
end entity;

architecture rtl of t is
  type rec_t is record
    n : integer;
  end record;
  signal x, y : rec_t;
  signal less : boolean;
  signal q0, q1 : std_logic;
  signal r0, r1, r2 : real := 0.0;
  constant c_mod : real := 5.0 mod 2.0;  -- Needs ieee.math_real
  constant c_area : time := 5 ns * 2 ns;
  constant c_sum : time := 5 ns + 1;
begin
  less <= x < y;
  q0 <= i ?= j;
  q1 <= b ?/= b;
  r0 <= r1 rem 2.0;
  r2 <= r1 * 2;

  process
  begin
    if ?? i then
      null;
    end if;
    if ?? b then
      null;
    end if;
    wait;
  end process;
end architecture;
