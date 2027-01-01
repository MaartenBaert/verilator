-- DESCRIPTION: Verilator: evaluated procedures that set a real in an array or a record
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture test of t is
  type one_t is array (0 to 0) of real;
  type reals_t is array (0 to 2) of real;
  type alone_t is record
    r : real;
  end record;
  type rec_t is record
    n : integer;
    r : real;
    a : reals_t;
  end record;
  type recs_t is array (0 to 1) of rec_t;

  procedure set(x : out real) is
  begin
    x := 2.5;
  end procedure;

  procedure double(x : inout real) is
  begin
    x := x * 2.0;
  end procedure;

  procedure nested(x : inout real; y : out real) is
  begin
    double(x);
    y := x + 1.0;
    double(x);
  end procedure;

  procedure fill(a : inout reals_t) is
  begin
    set(a(0));
    double(a(2));
  end procedure;

  -- Each of these gives a bound below, so that elaboration needs the value
  function alone return integer is
    variable a : one_t := (0 => 1.0);
    variable r : alone_t := (r => 1.5);
  begin
    set(a(0));
    double(r.r);
    return integer(a(0) * 4.0 + r.r);
  end function;

  function elements(k : integer) return integer is
    variable a : reals_t := (1.0, 2.0, 4.0);
  begin
    set(a(k));
    double(a(k + 1));
    nested(a(0), a(k));
    return integer(a(0) * 100.0 + a(1) * 10.0 + a(2));
  end function;

  function fields return integer is
    variable r : rec_t := (3, 0.5, (1.0, 2.0, 3.0));
    variable v : recs_t := (others => (0, 0.25, (others => 1.0)));
  begin
    double(r.r);
    set(r.a(1));
    fill(r.a);
    v(1) := r;
    fill(v(1).a);
    nested(v(0).r, v(0).a(2));
    return integer(v(1).a(0) * 1000.0 + v(1).a(1) * 100.0 + v(1).a(2) + r.r)
           + integer(v(0).r * 16.0) + integer(v(0).a(2) * 2.0) + v(1).n;
  end function;

  signal alone_s : std_logic_vector(1 to alone);
  signal elements_s : std_logic_vector(1 to elements(1));
  signal fields_s : std_logic_vector(1 to fields);
begin
  process
  begin
    assert alone_s'length = 13 report integer'image(alone_s'length) severity failure;
    assert elements_s'length = 438 report integer'image(elements_s'length) severity failure;
    assert fields_s'length = 2785 report integer'image(fields_s'length) severity failure;
    wait;
  end process;
end architecture;
