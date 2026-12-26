-- DESCRIPTION: Verilator: VHDL parameter passed on in a way its mode does not allow
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

use std.textio.all;

entity t is
end entity;

architecture a of t is
  -- Overloads and predefined procedures, so the class of the formal is known only per call
  procedure w(variable x : out integer) is
  begin
    x := 1;
  end procedure;
  procedure w(x : in bit) is
  begin
  end procedure;
  procedure p(a : in integer) is
  begin
    w(a);
  end procedure;
  procedure q(signal s : out bit) is
    variable l : line;
  begin
    write(l, s);
  end procedure;
  signal x : bit;
begin
  process
  begin
    p(1);
    q(x);
    wait;
  end process;
end architecture;
