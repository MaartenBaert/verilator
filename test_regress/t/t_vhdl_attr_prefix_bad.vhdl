-- DESCRIPTION: Verilator: VHDL attribute that its prefix does not have
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
  port (v : in bit_vector(1 downto 0));
end entity;

architecture a of t is
  type state_t is (run, stop);
  function f(x : integer) return bit_vector is
  begin
    return "10";
  end function;
  constant c0 : integer := bit_vector'("10")'undeclared;
  constant c1 : boolean := bit_vector'("10")'undeclared = 4;
  constant c2 : boolean := run'value("run") = run;
  constant c3 : integer := run'pos(stop) + 1;
begin
  assert v(1)'undeclared = 4;
  assert f(1)'undeclared = 4;
end architecture;
