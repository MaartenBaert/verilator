-- DESCRIPTION: Verilator: VHDL indexes out of range at run time
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

-- The comments have the values of k that are reported
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
package p is
  type word_arr is array (natural range <>) of std_logic_vector(3 downto 0);
  type rec is record
    a : std_logic_vector(5 downto 2);
    w : word_arr(1 to 3);
  end record;
  type recs is array (4 downto 1) of rec;
  type grid is array (0 to 2, 5 downto 3) of std_logic_vector(1 downto 0);
  type color is (red, green, blue);
  type by_color is array (red to green) of std_logic;
  type stage is array (color range <>) of std_logic_vector(3 downto 0);
  function pk(x : std_logic_vector; i : integer) return std_logic;
  function rot(x : std_logic_vector; i : integer) return std_logic_vector;
end;
package body p is
  function pk(x : std_logic_vector; i : integer) return std_logic is
  begin
    return x(i);  -- 4 to 9
  end;
  function rot(x : std_logic_vector; i : integer) return std_logic_vector is
    alias xx : std_logic_vector(x'length - 1 downto 0) is x;
    variable r : std_logic_vector(x'length - 1 downto 0);
  begin
    for j in xx'range loop
      r(j) := xx((j + i) mod x'length);  -- Never
    end loop;
    return r;
  end;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.p.all;
entity t is
end;
architecture a of t is
  signal clk, rst, t1 : std_logic := '0';
  signal k : integer := 2;
  signal kn : integer range 0 to 7 := 2;
  signal u3 : unsigned(2 downto 0) := "010";
  signal v : std_logic_vector(7 downto 0) := x"5a";
  signal up : std_logic_vector(3 to 6) := "1010";
  signal rs : recs := (others => (a => "1010", w => (others => x"3")));
  signal g : grid := (others => (others => "10"));
  signal col : color := red;
  signal bc : by_color := "10";
  signal st : stage(green to blue) := (x"1", x"2");
  alias av : std_logic_vector(1 to 8) is v;
  signal o : std_logic_vector(0 to 31) := (others => '0');
  signal w1, w2, w3 : std_logic_vector(7 downto 0) := x"00";
  signal rs2, rs3 : recs := (others => (a => "0000", w => (others => x"0")));
  signal nib : std_logic_vector(3 downto 0);
  signal dyn, tri : std_logic_vector(7 downto 0);
  signal n : integer := 1;
  signal sel : std_logic_vector(1 downto 0) := "00";
  signal m1, m2 : std_logic := '0';
begin
  o(0) <= v(k);  -- 8, 9
  o(1) <= up(k + 1);  -- 0, 1, 6 to 9
  o(2) <= av(k);  -- 0, 9
  o(3) <= rs(k).a(k);  -- 0, 5 to 9 and 0, 1, 6 to 9
  o(4) <= rs(k).w(k)(k);  -- 0, 5 to 9 and 0, 4 to 9 and 4 to 9
  o(5 to 6) <= g(k, k + 1);  -- 3 to 9 and 0, 1, 5 to 9
  o(7) <= bc(col);  -- For blue
  o(8) <= st(col)(0);  -- For red
  o(9) <= pk(v(3 downto 0), k);  -- 4 to 9
  o(10) <= rot(v, k)(0);  -- Never
  o(11) <= v(k + 3 downto k)(k + 1);  -- The slice: 5 to 9
  o(12) <= v(to_integer(u3));  -- Never
  o(13) <= v(kn);  -- Never
  process (all)
begin
  nib <= (others => '0');
  nib(n - 1 downto 0) <= v(n - 1 downto 0);  -- The target for n = 5; never the null slices
  dyn <= (others => '0');
  for i in v'range loop
    -- 8, 9
    if i < k then
      dyn(i) <= v(i + 1);
    end if;
  end loop;
end process;
process (clk, rst)
begin
if rst = '1' then
  w1 <= (others => '0');
elsif rising_edge(clk) then
  w1(k) <= '1';  -- Never, as the reset is active for 8 and 9
  w2(k + 1 downto k) <= "11";  -- 7
  rs2(k).w(k) <= x"f";  -- 0, 5 to 7 and 0, 4 to 7
  rs3(k).a(k + 1 downto k) <= "11";  -- 0, 5 to 7 and 0, 1, 5 to 7
  -- 7
  for i in 0 to 1 loop
    w3(k + i) <= '1';
  end loop;
end if;
end process;
process (all)
begin
if v(k) = '1' then
m1 <= '1';  -- 8, 9
elsif v(k + 1) = '1' then
m1 <= '0';  -- 7, and 8 and 9 if what v(k) reads is 0
else
m1 <= '0';
end if;
-- 8, 9
case v(k downto k) is
when "1" => m2 <= '1';
when others => m2 <= '0';
end case;
end process;
with sel select o(14) <= v(k) when "01", v(k + 1) when "10", '0' when others;  -- 9
gen : for i in 0 to 1 generate
b : block
signal x : std_logic;
begin
x <= v(k + i);  -- 8, 9 in the first copy, 7 to 9 in the second
o(15 + i) <= x;
end block;
end generate;
-- What is checked only reads k at the edge, so there is no VHDLSENS
process (clk)
variable x : std_logic := '0';
begin
if rising_edge(clk) and v((k * k + 1) mod 11) = '1' then  -- 3, 8
x := not x;
end if;
o(20) <= x;
end process;
o(21) <= v((k * k + 1) mod 11 - 2) when rising_edge(clk);  -- 0, 3, 8
inst : entity work.child port map (clk => clk, d => v(k), q => t1);  -- 8, 9
-- The index: 1 to 3, 5, 8. The large value that 'mod' reads is computed by the check itself.
o(22) <= v((((k * k + k * n + kn * k + n * n + 2 * k + kn * n + 3 * n + kn * kn + 5 * kn + k * 3)
mod 37 + k * n + kn * n) mod 7) downto 0)(n);
process
begin
for i in 0 to 9 loop
k <= i;
kn <= i mod 8;
u3 <= to_unsigned(i mod 8, 3);
n <= i mod 6;
sel <= std_logic_vector(to_unsigned(i mod 4, 2));
col <= color'val(i mod 3);
rst <= '1' when i > 7 else '0';
wait for 1 ns;
clk <= '1';
wait for 1 ns;
clk <= '0';
end loop;
k <= 8;
wait until v(k - 1) = '0';  -- Never
k <= 3;
wait;
end process;
end;
library ieee;
use ieee.std_logic_1164.all;
entity child is
port (clk, d : in std_logic; q : out std_logic);
end;
architecture a of child is
begin
process (clk) begin
if rising_edge(clk) then
q <= d;
end if;
end process;
end;
