-- DESCRIPTION: Verilator: VHDL objects of physical types at run time
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package p is
  constant HALF : time := 5 ns;
  type cfg_t is record
    n : integer;
    d : time;
  end record;
  type tv_t is array (natural range <>) of time;
  function scaled(t : time; n : integer) return time;
  procedure pause(t : time);
end package;
package body p is
  function scaled(t : time; n : integer) return time is
  begin
    return n * t;
  end function;
  procedure pause(t : time) is
  begin
    wait for t;
  end procedure;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use work.p.all;
entity s is
  generic (r : time := 1 ns; n : integer := 1);
  port (t : in time; o : out time; big : out boolean);
end entity;
architecture a of s is
begin
  o <= t + r * n;
  big <= t > 1 us;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.p.all;
entity t is end entity;
architecture a of t is
  subtype short_t is time range 2 ns to 1 ms;
  type res is range 0 to 1000000000
    units ohm; kohm = 1000 ohm; mohm = 1000 kohm; end units;
  signal d : time := 5 ns;
  signal u : time;
  signal sh : short_t;
  signal dl : delay_length;
  signal ti, o1, o2 : time := 0 ns;
  signal b1, b2 : boolean;
  signal r : res := 3 kohm;
  signal c : cfg_t := (3, 7 ns);
  signal v : tv_t(0 to 2) := (1 ns, 2 ns, 3 ns);
  signal i : integer := 3;
begin
  x1 : entity work.s generic map (r => 3 ns) port map (t => ti, o => o1, big => b1);
  x2 : entity work.s generic map (r => 4 ms, n => 2) port map (ti, o2, b2);

  main : process
    variable a, e : time := 10 ns;
    variable z : time;
    variable t0 : time;
    variable cv : cfg_t;
    variable q : integer;
    variable rl : real := 1.5;
    variable rv : res;
  begin
    assert u = time'left and z = time'low report "left " & time'image(u) severity failure;
    assert sh = 2 ns and dl = 0 ns report "left of a subtype" severity failure;
    assert rv = 0 ohm and r = 3000 ohm severity failure;
    assert time'high > 2 hr and time'pos(time'high) > 0 report "high" severity failure;
    assert short_t'high = 1 ms and short_t'left = 2 ns severity failure;
    t0 := now;
    assert t0 = 0 ns severity failure;
    wait for d;
    assert now = 5 ns severity failure;
    d <= d * 2;
    a := a + 2500 ps;
    wait for a;
    assert now - t0 = 17500 ps report time'image(now) severity failure;
    assert d = 10 ns severity failure;
    -- Values beyond 32 bits, and negative ones
    e := 3 sec;
    assert e > 2 sec and e / 1 sec = 3 and e / 2 = 1500 ms severity failure;
    e := 1 ns - 2 ns;
    assert e < 0 ns and e = -1 ns and abs e = 1 ns and -e = 1 ns severity failure;
    e := i * 1 us;
    assert e = 3000 ns severity failure;
    e := (-i) * 1 ms;
    assert e = -3 ms severity failure;
    e := rl * a;
    assert e = 18750 ps report time'image(e) severity failure;
    e := a / rl;
    assert e = 8333333 fs or e = 8333334 fs report time'image(e) severity failure;
    q := (100 ns) / a;
    assert q = 8 severity failure;
    e := 100 ns mod a;
    assert e = 0 ns severity failure;
    e := 105 ns rem a;
    assert e = 5 ns report time'image(e) severity failure;
    assert maximum(a, e) = a and minimum(a, e) = e severity failure;
    assert scaled(a, 4) = 50 ns and scaled(t => HALF, n => i) = 15 ns severity failure;
    if d = 10 ns then
      e := 1 hr;
    end if;
    assert e = 60 min report "hour" severity failure;
    pause(d);
    assert now = 27500 ps report time'image(now) severity failure;
    pause(i * 2500 ps);
    assert now = 35 ns report time'image(now) severity failure;
    -- Generics and ports
    ti <= 4 ns;
    wait for 1 ns;
    assert o1 = 7 ns and not b1 severity failure;
    assert o2 = 8 ms + 4 ns and not b2 severity failure;
    ti <= 2 us;
    wait for 1 ns;
    assert b1 and b2 and o2 = 8002 us severity failure;
    -- Elements of records and arrays
    cv := c;
    cv.d := cv.d + 1 ns;
    c <= cv;
    v(i - 1) <= 5 sec;
    wait for 1 ns;
    assert c.d = 8 ns and c.n = 3 severity failure;
    assert v = (1 ns, 2 ns, 5 sec) and v(i - 2) = 2 ns and v(i - 1) = 5 sec severity failure;
    r <= 2 mohm;
    wait for 1 ns;
    assert r = 2000 kohm and r / 1 kohm = 2000 severity failure;
    case i is
      when 3 => e := 9 ns;
      when others => e := 1 ns;
    end case;
    for k in v'range loop
      e := e + v(k);
    end loop;
    assert e = 5 sec + 12 ns severity failure;
    report time'image(e) & " " & time'image(d) & " " & to_string(d) & " " & time'image(-a)
      & " " & res'image(r) & " " & integer'image(time'pos(a) / 1000);
    -- A constant value has its unit too, and is exact
    report "fixed " & time'image(5 ns) & " " & to_string(time'high);
    assert time'image(5 ns) = "5000000 fs" severity failure;
    assert time'high = 9223372036854775807 fs severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
