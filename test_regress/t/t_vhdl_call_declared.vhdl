-- DESCRIPTION: Verilator: VHDL calls and operators follow the declaration that they are bound to
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- A generic function of a package, and generic operators left to the ones of the type
package counting is
  generic (
    type item;
    function next_of(x : item) return item;
    function "<"(l, r : item) return boolean is <>
  );
  function steps(from, limit : item) return natural;
end package;

package body counting is
  function steps(from, limit : item) return natural is
    variable at : item := from;
    variable n : natural := 0;
  begin
    while at < limit loop
      at := next_of(at);
      n := n + 1;
    end loop;
    return n;
  end function;
end package body;

package steps_pkg is
  function by_three(x : integer) return integer;
  function set(x : boolean) return boolean;
  type colour is (red, green, blue);
  function toggled(x : colour) return colour;
  alias verde is green [return colour];
  alias yes is true [return boolean];
end package;

package body steps_pkg is
  function by_three(x : integer) return integer is
  begin
    return x + 3;
  end function;
  function set(x : boolean) return boolean is
  begin
    return true;
  end function;
  function toggled(x : colour) return colour is
  begin
    if x = blue then
      return red;
    end if;
    return blue;
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- Any type, compared by whatever its actual has
entity cell is
  generic (
    type data;
    function "<="(l, r : data) return boolean is <>;
    function change(x : data) return data
  );
  port (
    clk : in std_logic;
    same : out boolean;
    n : in integer;
    p : out std_logic_vector(3 downto 0)
  );
end entity;

architecture rtl of cell is
  signal start, q : data;
  alias edge is rising_edge [std_ulogic return boolean];
begin
  process (clk)
  begin
    if edge(clk) then
      q <= change(q);
    end if;
  end process;
  same <= q = start and q <= start;
  p <= std_logic_vector(to_unsigned(n, 4));
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.steps_pkg.all;

entity t is
end entity;

architecture sim of t is
  package count_int is new work.counting
    generic map (item => integer, next_of => by_three);
  package count_bool is new work.counting
    generic map (item => boolean, next_of => set);

  signal clk : std_logic := '0';
  signal same_int, same_colour : boolean;
  signal p_int : unsigned(3 downto 0);
  signal p_flipped : std_logic_vector(3 downto 0);
  signal number : unsigned(7 downto 0) := x"02";
  signal sum : integer := 0;

  function invert(x : boolean) return boolean is
  begin
    return not x;
  end function;
  function flip(x : std_logic_vector) return std_logic_vector is
  begin
    return not x;
  end function;
  function first(x : unsigned) return integer is
  begin
    return to_integer(x) + 1;
  end function;

  procedure add(signal o : out integer; a : integer := 1; b : integer := 2; c : integer := 4) is
  begin
    o <= a + 10 * b + 100 * c;
  end procedure;

  -- One operator of the user beside the predefined ones
  function "+"(l : integer; r : colour) return integer is
  begin
    return l + colour'pos(r) * 1000;
  end function;
  function "and"(l, r : colour) return colour is
  begin
    if l = r then
      return l;
    end if;
    return red;
  end function;
  function "and"(l, r : bit) return bit is
  begin
    if l = '1' then
      return r;
    end if;
    return '0';
  end function;
begin
  -- A conversion on the side of the formal and of the actual, of a type and by a function
  u_int : entity work.cell
    generic map (data => integer, change => by_three)
    port map (clk => clk, invert(same) => same_int, n => to_integer(number), unsigned(p) => p_int);
  u_colour : entity work.cell
    generic map (data => colour, change => toggled)
    port map (clk => clk, same => same_colour, n => first(number), flip(p) => p_flipped);

  process
    variable c : colour := verde;
    variable b : boolean := yes;
    variable runs : natural := 0;
    variable o : bit;
    impure function touched return bit is
    begin
      runs := runs + 1;
      return '1';
    end function;
    impure function touched return boolean is
    begin
      runs := runs + 100;
      return true;
    end function;
  begin
    assert count_int.steps(0, 10) = 4 severity failure;
    assert count_bool.steps(false, true) = 1 severity failure;
    assert c = green and b severity failure;
    assert (green and c) = green and (c and blue) = red severity failure;
    assert 3 + blue = 2003 and "+"(3, 4) = 7 and "+"(l => 1, r => c) = 1001 severity failure;
    assert "+"(r => blue, l => 1) = 2001 severity failure;
    assert ieee.numeric_std."+"(number, 1) = 3 severity failure;
    -- The user's "and" has the value of both operands, a predefined one may skip the right one
    o := '0' and touched;
    assert o = '0' and runs = 1 severity failure;
    b := false and touched;
    assert not b and runs = 1 severity failure;
    b := bit'('0') = '1' or touched;
    assert b and runs = 101 severity failure;
    wait for 1 ns;
    assert not same_int and same_colour severity failure;
    assert p_int = "0010" and p_flipped = "1100" severity failure;
    add(sum, 3, c => open);
    wait for 1 ns;
    assert sum = 423 severity failure;
    add(b => 5, o => sum);
    wait for 1 ns;
    assert sum = 451 severity failure;
    add(sum, c => 7, a => open);
    clk <= '1';
    wait for 1 ns;
    assert sum = 721 severity failure;
    assert same_int and not same_colour severity failure;
    clk <= '0';
    wait for 1 ns;
    clk <= '1';
    wait for 1 ns;
    assert same_int and same_colour severity failure;
    number <= number + 1;
    wait for 1 ns;
    assert p_int = "0011" and p_flipped = "1011" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
