-- DESCRIPTION: Verilator: when VHDL indexes and resize are checked at run time
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity reg is
  port (clk : in std_logic; i : in integer; q : out std_logic);
end;
architecture a of reg is
  signal v : std_logic_vector(1 to 5) := "10101";
begin
  process (clk) begin
    if rising_edge(clk) then
      q <= v(i);
    end if;
  end process;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity guards is
end;
architecture a of guards is
  type mem is array (0 to 9) of std_logic_vector(7 downto 0);
  signal m : mem := (others => x"11");
  signal clk, we : std_logic := '0';
  signal n, k, base, off : integer := 0;
  signal y1, y2, y3, y4, y5 : std_logic_vector(7 downto 0);
  signal q1, q2, g1 : std_logic;
  signal v : std_logic_vector(7 downto 0) := x"a5";
  signal s : signed(15 downto 0) := (others => '0');
  signal r1, r2, r3 : signed(7 downto 0);
  signal nib : std_logic_vector(3 downto 0);
  function pick(x : mem; i : integer) return std_logic_vector is
  begin
    if i > 9 then
      return x"00";
    end if;
    return x(i);
  end;
  function sat(x : signed; w : natural) return signed is
    variable r : signed(w - 1 downto 0);
  begin
    r := resize(x, w);
    if x > 127 then
      r := to_signed(127, w);
    elsif x < -128 then
      r := to_signed(-128, w);
    end if;
    return r;
  end;
begin
  n <= base + off;  -- base and off change at different deltas
  off <= 9 - base;
  y1 <= m(n);  -- Never, when n has settled
  y2 <= m(k) when k < 10 else x"00";  -- Guarded
  y3 <= pick(m, k);  -- Guarded in a function
  y4 <= m(k);  -- 10, 11
  g1 <= '1' when k < 8 and v(k) = '1' else '0';  -- Guarded by a short circuit
  -- 9, 11, when we is 1
  process (all) begin
    y5 <= x"00";
    if we = '1' then
      y5 <= m(k + 1);
    end if;
  end process;
  -- 11, when we is 1; 9 is in range
  process (clk) begin
    if rising_edge(clk) then
      if we = '1' then
        m(k) <= std_logic_vector(to_unsigned(k, 8));
      end if;
    end if;
  end process;
  nib <= v(k + 3 downto k);  -- From 5
  u1 : entity work.reg port map (clk, k, q1);
  u2 : entity work.reg port map (clk, base + 1, q2);  -- u1 for 0 and from 6
  r1 <= resize(s, 8);  -- s over 127
  r2 <= sat(s, 8);  -- Also where the value is replaced
  r3 <= resize(s, 8) when s < 128 and s >= -128 else x"7f";
  process begin
    for i in 0 to 11 loop
      k <= i;
      base <= i mod 5;
      we <= '1' when i mod 3 = 0 or i = 11 else '0';
      s <= to_signed(i * 20 - 50, 16);
      wait for 1 ns;
      clk <= '1';
      wait for 1 ns;
      clk <= '0';
    end loop;
    wait;
  end process;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
package q is
  type mem is array (0 to 3) of std_logic_vector(7 downto 0);
  constant TAB : mem := (x"01", x"02", x"04", x"08");
  function look(i : integer) return std_logic_vector;
  function low(x : std_logic_vector) return integer;
end;
package body q is
  -- Reported for each call
  function look(i : integer) return std_logic_vector is
  begin
    return TAB(i);
  end;
  function low(x : std_logic_vector) return integer is
    variable i : integer := x'low;
  begin
    -- Never
    while i <= x'high and x(i) = '0' loop
      i := i + 1;
    end loop;
    return i;
  end;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.q.all;
entity lane is
  generic (OFF : integer);
  port (clk : in std_logic; k : in integer; o : out std_logic_vector(7 downto 0);
      c : out std_logic_vector(7 downto 0));
end;
architecture a of lane is
begin
  process (clk) begin
    if rising_edge(clk) then
      o <= look(k + OFF);
    end if;
  end process;
  c <= look(k - OFF);
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.q.all;
entity clocks is
end;
architecture a of clocks is
  signal clk, rst : std_logic := '1';
  signal k : integer := 0;
  signal o1, o2, c1, c2 : std_logic_vector(7 downto 0);
  signal v : std_logic_vector(7 downto 0) := x"81";
  signal y1, y2, y3 : std_logic := '0';
  signal cnt : unsigned(3 downto 0);
  signal ptr : integer;
  signal buf : std_logic_vector(7 downto 0);
  signal rd : std_logic;
  -- 8, 9
  procedure put(signal s : out std_logic_vector(7 downto 0); i : integer) is
  begin
    s <= (others => '0');
    s(i) <= '1';
  end;
  signal ps : std_logic_vector(7 downto 0);
begin
  a1 : entity work.lane generic map (1) port map (clk, k, o1, c1);
  a2 : entity work.lane generic map (2) port map (clk, k, o2, c2);
-- Clock and logic in one process
  process (clk, k)
begin
  y1 <= v(k);  -- 8, 9
  if rising_edge(clk) then
    y2 <= v(k + 1);  -- 7 to 9
  end if;
end process;
-- A variable that is read after the clock
process (clk)
variable i : integer range 0 to 15 := 0;
begin
if rising_edge(clk) then
  i := i + 3;
  if i > 9 then
    i := i - 9;
  end if;
  y3 <= v(i);  -- Every third edge
end if;
end process;
-- Nothing is known before the reset, but the reset is active at the start
process (clk, rst)
begin
if rst = '1' then
ptr <= 0;
buf <= x"00";
elsif rising_edge(clk) then
ptr <= (ptr + 1) mod 8;
buf(ptr) <= '1';  -- Never
end if;
end process;
rd <= buf(ptr);  -- Never
process (k) begin
put(ps, k);
end process;
process (all)
variable n : integer;
begin
n := low(v);
cnt <= to_unsigned(n, 4);
for i in 0 to 20 loop
exit when i > v'high;
-- Never
if v(i) = '1' then
n := n + 1;
end if;
end loop;
for i in 0 to 20 loop
next when i > 7;
-- Never
if v(i) = '1' then
n := n + 1;
end if;
end loop;
end process;
process begin
wait for 2 ns;
rst <= '0';
for i in 0 to 9 loop
k <= i;
wait for 1 ns;
clk <= '0';
wait for 1 ns;
clk <= '1';
end loop;
-- 9
if v(k) = '0' then
null;
end if;
report "end";
wait;
end process;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity forms is
end;
architecture a of forms is
signal clk : std_logic := '0';
signal k, n : integer := 0;
signal oe : std_logic := '0';
signal v : std_logic_vector(7 downto 0) := x"a5";
signal t : std_logic_vector(3 downto 0) := x"0";
signal tc : std_logic_vector(3 downto 0);
signal b : std_logic;
signal y1, y2, y3, y4, y5, y6 : std_logic := '0';
signal d : std_logic_vector(3 downto 0);
signal ag : std_logic_vector(1 downto 0);
signal f : std_logic := '0';
signal s, s2 : signed(7 downto 0) := x"00";
signal r1, r2 : signed(3 downto 0);
signal cnt : integer := 0;
signal tw : std_logic_vector(7 downto 0) := x"00";
signal lat : std_logic := '0';
procedure copy(signal a : in std_logic; signal q : out std_logic) is
begin
q <= a;
end;
function inner(x : std_logic_vector; i : integer) return std_logic is
variable r : std_logic := '0';
begin
if i >= 0 and i <= x'high then
return x(i);
end if;
return r;
end;
begin
b <= v(k) when oe = '1' else 'Z';  -- 8, as oe is 0 for 9
p1 : copy(v(3), y1);
ag <= (v(k), v(0));  -- 8, 9
y2 <= inner(v, k + 3);  -- Never
y3 <= v(k) and v(n) when n > k else v(n) when n < 8 else '0';  -- 0, 1
process (clk) begin
-- 8 and twice 9, at the falling edges
if falling_edge(clk) and v(k) = '1' then
y4 <= '1';
end if;
if rising_edge(clk) then
cnt <= cnt + 1;
-- Never
case k is
when 0 to 7 => y5 <= v(k);
when others => y5 <= '0';
end case;
-- Never
for i in 0 to 3 loop
if i + k > 7 then
  exit;
end if;
d(i) <= v(i + k);
end loop;
r1 <= resize(s, 4);  -- 8, 9
r2 <= resize(s + s2, r2'length) + resize(resize(signed'("10101001"), 5), 3);  -- Never, also as constants are not checked
tw(to_integer(unsigned(std_logic_vector(s(3 downto 0))))) <= '1';  -- 8, 9
end if;
end process;
-- A latch: 8
process (oe, k, v) begin
if oe = '1' then
lat <= v(k);
end if;
end process;
y6 <= v(v'low + k) when rising_edge(clk) and oe = '1';  -- 8
process begin
for i in 0 to 9 loop
k <= i;
n <= 9 - i;
oe <= '1' when i mod 3 = 2 else '0';
s <= to_signed(i, 8);
s2 <= to_signed(-i, 8);
wait for 1 ns;
clk <= '1';
wait for 1 ns;
clk <= '0';
end loop;
wait;
end process;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity edges is
end;
architecture a of edges is
signal clk : std_logic := '0';
signal k : integer := 0;
signal v : std_logic_vector(3 downto 0) := "0101";
signal q, q2, q3 : std_logic := '0';
signal en : std_logic := '0';
signal s : signed(7 downto 0) := x"00";
signal c1, c2, c3, c4 : std_logic;
-- Calls of constants. Elaboration evaluates f, which then is not checked.
function f(i : integer) return std_logic is
variable w : std_logic_vector(3 downto 0) := "0011";
begin
return w(i + 2);
end;
function g(x : std_logic; i : integer) return std_logic is
variable w : std_logic_vector(3 downto 0) := "0011";
begin
w(0) := x;
return w(i + 2);
end;
function h(x : std_logic) return std_logic is
variable w : std_logic_vector(3 downto 0) := "0011";
variable i : integer := 2;
begin
i := i + 2;
w(0) := x;
return w(i);
end;
begin
q <= not q when rising_edge(clk) and v(k) = '1';  -- 4, 5
q2 <= '0' when en = '1' else v(1) when rising_edge(clk) and resize(s, 4) = 0;  -- 3 to 5
q3 <= '1' when rising_edge(clk) else '0' when v(k) = '1' and en = '1';
c1 <= f(1);
c2 <= f(2);
c3 <= g(v(0), 2);
c4 <= h(v(0));
process begin
for i in 0 to 5 loop
k <= i;
s <= to_signed(i * 3, 8);
wait for 1 ns;
clk <= '1';
wait for 1 ns;
clk <= '0';
end loop;
wait;
end process;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
-- Arrays whose bounds are known at run time
entity bounds is
end;
architecture a of bounds is
  signal en : std_logic := '1';
  signal k : integer := 0;
  signal q1 : std_logic_vector(5 downto 1);
  signal c : std_logic_vector(7 downto 0) := x"5a";
  signal d1, d2 : std_logic;
  function f(a : std_logic; n : integer) return std_logic_vector is
    variable b : integer := n;
    subtype t is integer range b + 4 downto b;
    variable v : unsigned(t) := (others => '1');
  begin
    for i in 2 downto 0 loop
      v((i - 1) + v'low) := a;  -- Always, for i = 0
    end loop;
    v(n + 3) := a;  -- Never
    v(5) := '0';  -- 5, 6
    return std_logic_vector(v);
  end;
  function g(x : std_logic_vector; i : integer) return std_logic is
  begin
    return x(i);
  end;
begin
  q1 <= f(en, k + 1);
  process (all)
    variable j : integer range 0 to 4;
  begin
    j := k mod 4;
    d1 <= g(c(j + 3 downto j), k);  -- From 4
  end process;
  d2 <= g(c(6 downto 3), k);  -- 0 to 2
  process begin
    for i in 0 to 6 loop
      k <= i;
      wait for 1 ns;
    end loop;
    wait;
  end process;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
-- A process that reads what it drives is no loop (UNOPTFLAT) once V3Dfg took it apart
entity apart is
end;
architecture a of apart is
  signal op : integer range 0 to 3 := 0;
  signal a, b, y : std_logic_vector(31 downto 0) := x"01234567";
  signal p, q : std_logic;
  function same(a, b : std_logic_vector(31 downto 0); first : integer) return std_logic_vector is
    variable r : std_logic_vector(31 downto 0) := (others => '0');
    variable hi, lo : integer;
  begin
    for i in first to 4 loop
      hi := 8 * i - 1;
      lo := 8 * (i - 1);
      r(hi downto lo) := a(hi downto lo) xnor b(hi downto lo);
    end loop;
    return r;
  end;
begin
  process (all)
    variable v : std_logic_vector(31 downto 0);
  begin
    p <= a(0) xor a(8);
    q <= p xor a(16);
    case op is
      when 0 => v := a and b;
      when 1 => v := same(a, b, 1);
      when 2 => v := (others => q);
      when others => v := (others => a(op + to_integer(unsigned(b(6 downto 2)))));  -- 28, 34
    end case;
    y <= v;
  end process;
  process begin
    for i in 0 to 3 loop
      op <= i;
      wait for 1 ns;
    end loop;
    assert y = x"00000000" report "y3";
    b <= (others => '1');
    op <= 1;
    wait for 1 ns;
    assert y = x"01234567" report "y1";
    op <= 3;
    wait;
  end process;
end;
library ieee;
use ieee.std_logic_1164.all;
-- The copies of a generate statement, by the name of the parameter
entity copies is
end;
architecture a of copies is
  type color is (red, green);
  type by_bool is array (boolean) of std_logic;
  type by_char is array (character range 'a' to 'b') of std_logic;
  type by_color is array (color) of std_logic;
  signal k : integer := 0;
  signal v : std_logic_vector(3 downto 0) := "0101";
  signal b : by_bool;
  signal h : by_char;
  signal e : by_color;
  signal z : std_logic_vector(6 downto 5);
  -- Elaboration evaluates a call of constants, which then is not checked
  constant TABLE : std_logic_vector(0 to 4) := "11011";
  function get(i : integer) return std_logic_vector is
    variable r : std_logic_vector(1 to 3) := "010";
  begin
    r(2) := TABLE(i - 1);
    return r;
  end;
  signal f : std_logic_vector(1 to 3);
begin
  f <= get(0);
  g1 : for i in boolean generate b(i) <= v(k); end generate;
  g2 : for i in 'a' to 'b' generate h(i) <= v(k); end generate;
  g3 : for i in color generate e(i) <= v(k); end generate;
  g4 : for i in z'range generate z(i) <= v(k); end generate;
  process begin
    wait for 1 ns;
    k <= 4;
    wait for 1 ns;
    assert f(1) = '0' and f(3) = '0' report "value of a call";
    k <= 1;
    wait;
  end process;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
-- Actuals that overlap, so that a check needs a value from before the procedure changed it
entity actuals is
end;
architecture a of actuals is
  constant CX : std_logic_vector(31 downto 0) := x"5a3c96e1";
  signal clk : std_logic := '0';
  signal n : integer := 0;
  signal c : integer := 0;
  signal b1, b2, b3, b4, b5, b6 : std_logic;
  signal d : std_logic;
  signal v : std_logic_vector(7 downto 0) := x"5a";
begin
  process (clk)
    variable g, h : integer := 0;
    variable b : std_logic;
    -- Never, as v is always in range for the value of hi before
    procedure down(hi : in integer; v : inout integer; r : out std_logic) is
    begin
      v := v - 1;
      r := CX(hi downto 0)((v + 1) mod 32);
    end;
    -- The same with the variable itself
    procedure direct(v : inout integer; r : out std_logic) is
    begin
      v := v - 1;
      r := CX(g downto 0)((v + 1) mod 32);
    end;
    procedure loops(hi : in integer; v : inout integer; r : out std_logic) is
      variable q : std_logic := '0';
    begin
      for i in 1 to 3 loop
        q := q xor CX(hi + 3 downto 0)((v + i) mod 32);
        v := v - 1;
      end loop;
      r := q;
    end;
    -- Always: what it changes is another variable
    procedure apart(hi : in integer; v : inout integer; r : out std_logic) is
    begin
      v := v + 1;
      r := CX(hi downto 0)(v);
    end;
    -- Always: a signal still has its value after an assignment
    procedure later(hi : in integer; signal s : inout integer; r : out std_logic) is
    begin
      s <= s + 1;
      r := CX(hi downto 0)(s + 1);
    end;
    -- Always: the result replaces the actual only after the call
    function result(hi : integer) return integer is
      variable r : integer;
    begin
      r := hi + 1;
      if CX(hi downto 0)(r) = '1' then
        r := r + 32;
      end if;
      return r;
    end;
  begin
    if rising_edge(clk) then
      g := n;
      down(g, g, b);
      b1 <= b;
      g := n;
      direct(g, b);
      b2 <= b;
      g := n;
      loops(g, g, b);
      b3 <= b;
      g := n;
      h := n;
      apart(g, h, b);
      b4 <= b;
      later(c, c, b);
      b5 <= b;
      g := result(g);
      b6 <= to_unsigned(g, 8)(0);
    end if;
  end process;
  -- From 20, where the third alternative starts to leave the range; the others never
  d <= v(n) when n < 8 else v(n - 8) when n < 16 else v(n - 12) when n < 22 else '0';
  process begin
    for i in 4 to 23 loop
      n <= i;
      wait for 1 ns;
      clk <= '1';
      wait for 1 ns;
      clk <= '0';
    end loop;
    wait;
  end process;
end;
library ieee;
use ieee.std_logic_1164.all;
entity t is
end;
architecture a of t is
begin
  guards_i : entity work.guards;
  clocks_i : entity work.clocks;
  forms_i : entity work.forms;
  edges_i : entity work.edges;
  bounds_i : entity work.bounds;
  apart_i : entity work.apart;
  copies_i : entity work.copies;
  actuals_i : entity work.actuals;
end;
