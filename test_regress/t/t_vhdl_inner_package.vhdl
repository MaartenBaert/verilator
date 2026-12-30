-- DESCRIPTION: Verilator: instances of generic packages in the declarative part of a unit
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package counted is
  generic (
    step : integer;
    type item;
    function image(x : item) return integer
  );
  constant twice : integer := 2 * step;
  signal total : integer := step;
  type pair is record
    left, right : item;
  end record;
  function add(a : integer) return integer;
  function sum(p : pair) return integer;
  procedure count(signal s : inout integer);
end package;

package body counted is
  constant offset : integer := twice + 1;
  function add(a : integer) return integer is
  begin
    return a + step;
  end function;
  function sum(p : pair) return integer is
  begin
    return image(p.left) + image(p.right) + add(offset);
  end function;
  procedure count(signal s : inout integer) is
  begin
    s <= s + step;
  end procedure;
end package body;

library ieee;
use ieee.std_logic_1164.all;

entity caller is
  generic (function f(a : integer) return integer);
  port (
    a : in integer;
    o : out integer
  );
end entity;

architecture rtl of caller is
begin
  o <= f(a);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity unit is
  generic (
    g : integer;
    width : integer
  );
  port (
    clk : in std_logic;
    a : in integer;
    o1, o2, o3, o4, o5 : out integer
  );
end entity;

architecture first of unit is
  constant c : integer := g + 1;
  subtype word is unsigned(width - 1 downto 0);
  function weight(x : word) return integer is
  begin
    return c * to_integer(x);
  end function;
  package p is new work.counted generic map (step => c, item => word, image => weight);
  constant from_p : integer := p.twice + p.add(1);
  type color is (red, green, blue);
  function place(x : color) return integer is
  begin
    return color'pos(x) + from_p;
  end function;
  package q is new work.counted generic map (step => from_p, item => color, image => place);
  type list is array (0 to p.twice) of p.pair;
  signal items : list := (others => (left => to_unsigned(1, width), right => to_unsigned(2, width)));
  function both(a : integer) return integer is
  begin
    return p.add(a) * q.add(a);
  end function;
begin
  o1 <= p.sum(items(p.twice)) + a;
  o2 <= q.sum((green, blue));
  o3 <= p.total;
  o4 <= list'length;
  process (clk)
  begin
    if rising_edge(clk) then
      p.count(p.total);
    end if;
  end process;
  u : entity work.caller
    generic map (f => both)
    port map (a, o5);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity other is
  port (
    a : in integer;
    o : out integer
  );
end entity;

-- A package with the name of one of another unit
architecture first of other is
  function same(x : integer) return integer is
  begin
    return x;
  end function;
  package p is new work.counted generic map (step => 1000, item => integer, image => same);
begin
  o <= p.add(a) + p.sum((1, 2));
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture test of t is
  signal clk : std_logic := '0';
  signal a : integer := 5;
  type outputs is array (1 to 5) of integer;
  signal x, y : outputs;
  signal z : integer;
begin
  u1 : entity work.unit
    generic map (g => 2, width => 4)
    port map (clk, a, x(1), x(2), x(3), x(4), x(5));
  u2 : entity work.unit
    generic map (g => 5, width => 8)
    port map (clk, a, y(1), y(2), y(3), y(4), y(5));
  u3 : entity work.unit
    generic map (g => 5, width => 8)
    port map ('0', a, open, open, z, open, open);
  u4 : entity work.other
    port map (a, open);
  process
    procedure check(got : integer; expected : integer; name : string) is
    begin
      assert got = expected
        report "Wrong " & name & ": " & integer'image(got) & ", not " & integer'image(expected)
        severity failure;
    end procedure;
  begin
    for i in 1 to 3 loop
      wait for 1 ns;
      clk <= '1';
      wait for 1 ns;
      clk <= '0';
    end loop;
    wait for 1 ns;
    -- c = 3: 3 * (1 + 2) + (2 * 3 + 1) + 3 + 5
    check(x(1), 24, "sum");
    -- from_p = 6 + 4 = 10: (1 + 10) + (2 + 10) + 21 + 10
    check(x(2), 54, "sum of an enumeration");
    check(x(3), 12, "signal");
    check(x(4), 7, "length");
    check(x(5), 8 * 15, "function of the architecture");
    -- c = 6: 6 * 3 + 13 + 6 + 5
    check(y(1), 42, "sum, second instance");
    -- from_p = 12 + 7 = 19: 20 + 21 + 39 + 19
    check(y(2), 99, "sum of an enumeration, second instance");
    check(y(3), 24, "signal, second instance");
    check(y(4), 13, "length, second instance");
    check(y(5), 11 * 24, "function, second instance");
    check(z, 6, "signal of an instance without a clock");
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
