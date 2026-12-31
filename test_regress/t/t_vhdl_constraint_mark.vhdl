-- DESCRIPTION: Verilator: VHDL subtype name as the constraint of an element
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package t_mark_pkg is
  subtype inner_t is natural range 6 downto 0;
  type col_t is (red, green, blue);
  subtype warm_t is col_t range red to green;
  type rec_t is record
    x : unsigned;
    n : integer;
  end record;
  type list_t is array (natural range <>) of unsigned;
  type part_t is record
    v : list_t;
  end record;
  type whole_t is record
    p : part_t;
  end record;
end package;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture sim of t is
  type vec_t is array (integer range <>) of unsigned;
  type mat_t is array (integer range <>) of vec_t;
  subtype outer_t is natural range 0 to 2;
  subtype inner_t is natural range 6 downto 0;
  signal s : vec_t(outer_t)(inner_t) := (others => (others => '1'));
  signal m : mat_t(0 to 1)(outer_t)(inner_t);
  signal n : mat_t(0 to 1)(0 to 2)(inner_t);

  -- A selected name, and a range of a subtype that is written out, at every place
  type color_t is array (work.t_mark_pkg.col_t range <>) of unsigned;
  type plane_t is array (natural range <>, natural range <>) of unsigned;
  type recs_t is array (natural range <>) of work.t_mark_pkg.rec_t;
  subtype two_t is natural range 0 to 1;
  subtype open_t is vec_t(open)(work.t_mark_pkg.inner_t);
  signal a : vec_t(0 to 1)(work.t_mark_pkg.inner_t);
  signal b : vec_t(two_t)(work.t_mark_pkg.inner_t range 3 downto 1);
  signal c : color_t(work.t_mark_pkg.warm_t)(work.t_mark_pkg.inner_t);
  signal d : plane_t(two_t, work.t_mark_pkg.inner_t)(natural range 4 downto 0);
  signal e : recs_t(two_t)(x(work.t_mark_pkg.inner_t));
  signal f : work.t_mark_pkg.whole_t(p(v(two_t)(work.t_mark_pkg.inner_t)));
  signal g : work.t_mark_pkg.whole_t(p(v(natural range 1 to 3)(2 downto 0)));
  signal h : unsigned(work.t_mark_pkg.inner_t);
  signal i : color_t(work.t_mark_pkg.col_t)(two_t);
  signal j : open_t(two_t);
  -- One `open` is for all indexes of the array type
  type planes_t is array (natural range <>) of plane_t;
  type deep_t is record
    p : plane_t;
  end record;
  subtype plane5_t is plane_t(open)(4 downto 0);
  subtype planes3_t is planes_t(open)(open)(work.t_mark_pkg.inner_t);
  subtype deep4_t is deep_t(p(open)(3 downto 0));
  -- Each index of an element of a record has its own type
  type grid_t is array (natural range <>, work.t_mark_pkg.col_t range <>, boolean range <>)
    of unsigned;
  type grids_t is array (natural range <>) of grid_t;
  type box_t is record
    g : grid_t;
    h : grids_t;
  end record;
  subtype flags_t is boolean range false to true;
  signal p : box_t(g(two_t, work.t_mark_pkg.warm_t, flags_t)(work.t_mark_pkg.inner_t),
                   h(1 to 3)(4 to 5, work.t_mark_pkg.col_t, true to true)(1 downto 0));
  subtype box4_t is box_t(h(open)(open)(3 downto 0));
  signal q : box4_t(g(0 to 2, work.t_mark_pkg.red to work.t_mark_pkg.red, flags_t)(two_t),
                    h(1 to 2)(two_t, work.t_mark_pkg.warm_t, flags_t));
  signal k : plane5_t(two_t, 1 to 3);
  signal l : planes3_t(1 to 4)(two_t, 1 to 3);
  signal o : deep4_t(p(two_t, 1 to 3));

  procedure check(v : in vec_t) is
    subtype o_t is natural range 0 to v'length - 1;
    subtype i_t is natural range v(v'low)'length - 1 downto 0;
    constant c : vec_t(o_t)(i_t) := (others => (others => '0'));
    alias w : vec_t(o_t)(i_t) is v;
    variable x : vec_t(0 to 3)(i_t) := (others => (others => '0'));
  begin
    assert c'length = 3 and c(0)'length = 7 and c(0)'high = 6 and c(2) = 0 severity failure;
    assert w(1) = 127 severity failure;
    x(3) := w(2) - 1;
    assert x'length = 4 and x(3) = 126 and x(0) = 0 severity failure;
  end procedure;
begin
  process
  begin
    m(1)(2) <= to_unsigned(77, 7);
    n(0)(1) <= to_unsigned(5, 7);
    wait for 1 ns;
    check(s);
    assert m(1)'length = 3 and m(1)(2)'left = 6 and m(1)(2) = 77 severity failure;
    assert n(0)'length = 3 and n(0)(1)'left = 6 and n(0)(1) = 5 severity failure;
    assert a'length = 2 and a(1)'left = 6 severity failure;
    assert b(1)'left = 3 and b(0)'right = 1 severity failure;
    assert c'length = 2 and c(work.t_mark_pkg.green)'length = 7 severity failure;
    assert d'length(1) = 2 and d'length(2) = 7 and d(0, 0)'length = 5 severity failure;
    assert e'length = 2 and e(1).x'left = 6 severity failure;
    assert f.p.v'length = 2 and f.p.v(1)'length = 7 severity failure;
    assert g.p.v'left = 1 and g.p.v'right = 3 and g.p.v(1)'length = 3 severity failure;
    assert h'left = 6 severity failure;
    assert i'length = 3 and i(work.t_mark_pkg.blue)'length = 2 severity failure;
    assert j'length = 2 and j(1)'left = 6 severity failure;
    assert k'length(1) = 2 and k'length(2) = 3 and k(1, 3)'length = 5 severity failure;
    assert l'length = 4 and l(4)'length(1) = 2 and l(4)'length(2) = 3 severity failure;
    assert l(4)(1, 3)'length = 7 severity failure;
    assert o.p'length(1) = 2 and o.p'length(2) = 3 and o.p(1, 3)'length = 4 severity failure;
    p.h(3)(5, work.t_mark_pkg.blue, true) <= "10";
    p.g(1, work.t_mark_pkg.green, false) <= to_unsigned(99, 7);
    wait for 1 ns;
    assert p.g'length(1) = 2 and p.g'length(2) = 2 and p.g'length(3) = 2 severity failure;
    assert p.g(1, work.t_mark_pkg.green, false) = 99 severity failure;
    assert p.h'length = 3 and p.h(1)'left(1) = 4 and p.h(1)'length(2) = 3 severity failure;
    assert p.h(3)'length(3) = 1 and p.h(3)(5, work.t_mark_pkg.blue, true) = "10" severity failure;
    assert q.g'length(1) = 3 and q.g'length(2) = 1 severity failure;
    assert q.h'length = 2 and q.h(2)(1, work.t_mark_pkg.green, true)'length = 4 severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
