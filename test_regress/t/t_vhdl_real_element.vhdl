-- DESCRIPTION: Verilator: arrays and records with real elements as signals and variables
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity scale is
  port (
    x : in real;
    y : out real
  );
end entity;

architecture rtl of scale is
begin
  y <= x * 2.0;
end architecture;

package p is
  type vec_t is array (natural range <>) of real;
  type point_t is record
    x, y : real;
    n : integer;
  end record;
  type path_t is array (0 to 1) of point_t;
  constant taps_c : vec_t := (1.0, 2.5);
end package;

use work.p.all;

entity gain is
  generic (taps : vec_t := (0.0, 0.0, 0.0));
  port (y : out real);
end entity;

architecture rtl of gain is
begin
  y <= taps(1) * real(taps'length);
end architecture;

use work.p.all;

entity parts is
  port (
    v : in vec_t(0 to 1);
    p : in point_t;
    o : out vec_t(0 to 1)
  );
end entity;

architecture rtl of parts is
begin
  o(0) <= v(0) * 100.0 + v(1) * 10.0 + p.x + p.y;
  o(1) <= real(p.n);
end architecture;

use work.p.all;

entity sum is
  port (
    v : in vec_t(0 to 2);
    p : out point_t
  );
end entity;

architecture rtl of sum is
begin
  p.x <= v(0) + v(1) + v(2);
  p.y <= maximum(v);
  p.n <= integer(v(2));
end architecture;

use work.p.all;

entity t is end entity;

architecture rtl of t is
  type mat_t is array (0 to 1, 0 to 1) of real;
  signal clk : bit := '0';
  signal s : vec_t(0 to 2) := (1.5, others => 0.0);
  signal m : mat_t := ((1.0, 2.0), (3.0, 4.0));
  signal path : path_t := (others => (0.5, 0.25, 7));
  signal pt : point_t;
  signal def : vec_t(1 to 2);
  signal scaled : vec_t(0 to 2);
  signal reg : vec_t(0 to 2) := (others => 0.0);
  signal i : integer := 1;
  -- Without initial values, whole and in parts
  type mixed_t is record
    flag : bit;
    n : integer;
    gain : real;
  end record;
  type long_t is array (0 to 99) of real;
  signal mixed : mixed_t;
  signal long : long_t;
  signal some : vec_t(0 to 2);
  signal part0, part1, pair0, pair1 : real;
  signal gained : real;
  signal trace, r : real := 0.0;
  function dot(a, b : vec_t) return real is
    variable acc : real := 0.0;
  begin
    for k in a'range loop
      acc := acc + a(k) * b(k);
    end loop;
    return acc;
  end function;
  function build(a : real; n : integer) return vec_t is
    variable v : vec_t(0 to 2) := (others => a);
  begin
    v(1) := a + 1.0;
    if n = 1 then
      v(2) := -a;
    end if;
    return v;
  end function;
  function shifted(q : point_t; d : real) return point_t is
    variable o : point_t := q;
  begin
    o.x := o.x + d;
    return o;
  end function;
  procedure inc(x : inout real; y : out real; variable v : inout vec_t) is
  begin
    x := x + 1.0;
    y := x * 10.0;
    v(v'high) := x;
  end procedure;
begin
  clk <= not clk after 5 ns when now < 100 ns else clk;
  trace <= m(0, 0) + m(i, i);
  gen : for k in 0 to 2 generate
    u : entity work.scale port map (x => s(k), y => scaled(k));
  end generate;
  some(0) <= r;
  parts_u : entity work.parts
    port map (v(0) => s(0), v(1) => 1.0, p.x => m(0, 1), p.y => 0.5, p.n => i,
              o(0) => part0, o(1) => part1);
  (pair0, pair1) <= s(1 to 2);
  gain_u : entity work.gain generic map (taps_c) port map (gained);
  sum_u : entity work.sum port map (v => s, p => pt);
  process (clk)
  begin
    if clk'event and clk = '1' then
      reg(i) <= reg(i) + s(0);
    end if;
  end process;
  process
    variable a, b : vec_t(0 to 2) := (0.0, 1.0, 2.0);
    variable q : point_t := (1.0, 2.0, 3);
    variable x : path_t;
    variable u, w : real;
    variable k : integer;
  begin
    wait for 1 ns;
    assert trace = 5.0 and gained = 5.0 severity failure;
    assert def(1) = real'left and pt.x = 1.5 and pt.y = 1.5 and pt.n = 0 severity failure;
    assert scaled = (3.0, 0.0, 0.0) severity failure;
    m(i, 1) <= 40.0;
    s(i + 1) <= s(0) + 0.75;
    path(i).y <= path(0).x * 3.0;
    wait for 1 ns;
    assert trace = 41.0 severity failure;
    assert s = (1.5, 0.0, 2.25) and scaled(2) = 4.5 severity failure;
    assert pt.x = 3.75 and pt.y = 2.25 and pt.n = 2 severity failure;
    assert path(1).y = 1.5 and path(1).x = 0.5 and path(0).y = 0.25 severity failure;
    a(i) := s(2);
    a(2) := a(i) * 2.0;
    assert a = (0.0, 2.25, 4.5) severity failure;
    assert dot(a, s) = 4.5 * 2.25 and dot(b, b) = 5.0 severity failure;
    b := build(s(0), i);
    assert b = (1.5, 2.5, -1.5) severity failure;
    -- The two zeros are equal and have different bits
    b := (0.0, 1.0, r);
    a := (-b(0), 1.0, -r);
    assert a = b and not (a /= b) severity failure;
    q := shifted(q, s(0));
    assert q = (2.5, 2.0, 3) and q.x > q.y severity failure;
    inc(q.x, q.y, a);
    assert q = (3.5, 35.0, 3) and a(2) = 3.5 severity failure;
    inc(a(0), a(1), b);
    assert a(0) = 1.0 and a(1) = 10.0 and b(2) = 1.0 severity failure;
    assert mixed.gain = real'left and mixed.n = integer'left severity failure;
    assert long(0) = real'left and long(99) = real'left severity failure;
    assert some(0) = 0.0 and some(1) = real'left and some(2) = real'left severity failure;
    assert part0 = 150.0 + 10.0 + 2.0 + 0.5 and part1 = 1.0 severity failure;
    assert pair0 = 0.0 and pair1 = 2.25 severity failure;
    (u, w, k) := q;
    assert u = 3.5 and w = 35.0 and k = 3 severity failure;
    (w, a(2)) := vec_t'(u & w);
    assert w = 3.5 and a = (1.0, 10.0, 35.0) severity failure;
    a := s(0 to 1) & u;
    assert a = (1.5, 0.0, 3.5) severity failure;
    x := (path(1), q);
    path <= x;
    wait for 1 ns;
    assert path(1) = q severity failure;
    assert path(0).y = 1.5 and path(1).n = 3 severity failure;
    wait until reg(1) = 3.0;
    assert reg(0) = 0.0 and maximum(reg) = 3.0 and minimum(reg) = 0.0 severity failure;
    std.env.finish;
    wait;
  end process;
end architecture;
