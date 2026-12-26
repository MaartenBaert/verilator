-- DESCRIPTION: Verilator: VHDL ports of arrays and records with unconstrained elements
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The actual gives each index range that the type of the port leaves open

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
package p is
  type sa is array (natural range <>) of signed;
  type mv is array (natural range <>) of std_logic_vector;
  type inr is record a : std_logic_vector(3 downto 0); b : std_logic_vector; end record;
  type outr is record i : inr; d : mv; k : std_logic; end record;
  type ints is record x : integer_vector; end record;
  type mat is array (natural range <>, natural range <>) of std_logic;
end package;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.p.all;
entity sh is
  generic (stages : natural := 11; bits : natural := 4);
  port (clk : in std_logic; x : in std_logic_vector(bits - 1 downto 0);
  y : out std_logic_vector(bits - 1 downto 0); all_o : out mv(1 to stages - 1)(bits - 1 downto 0));
end entity;
architecture a of sh is
  signal r : sa(1 to stages - 1)(bits - 1 downto 0) := (others => (others => '0'));
  signal q : mv(stages - 2 downto 0)(bits - 1 downto 0) := (others => (others => '0'));
begin
  process (clk) begin
    if rising_edge(clk) then
      r <= signed(x) & r(1 to stages - 2);
      q <= q(q'high - 1 downto 0) & x;
    end if;
  end process;
  y <= std_logic_vector(r(stages - 1));
  g : for i in q'range generate all_o(i + 1) <= q(i); end generate;
end architecture;
library ieee; use ieee.std_logic_1164.all; use work.p.all;
entity u is
  port (m : in mv; r : in outr; e : in mv(open)(1 downto 0); v : in ints; tt : in mat; h : out mv;
  o : out integer; f : out integer; l : out integer);
end entity;
architecture a of u is
  signal rr : r'subtype;
begin
  rr <= r;
  g : for i in m'range generate h(i) <= not m(i); end generate;
  process (all)
    variable s : integer;
    variable vv : v'subtype;
  begin
    vv := v; s := 0;
    for i in vv.x'reverse_range loop
      if vv.x(i) > 0 then s := vv.x(i); exit; end if;
    end loop;
    o <= s;
    s := 0;
    for i in rr.d'range loop
      if rr.d(i)(rr.d(i)'left) = '1' then s := s + 2 ** i; end if;
    end loop;
    if rr.i.b = x"ffff" then s := s + 100; end if;
    if e(e'left) = "10" and rr.i.a = "1010" and rr.k = '1' then s := s + 1000; end if;
    f <= s;
    l <= m'length + 10 * m(m'left)'length + 100 * rr.i.b'length
         + 10000 * rr.d'length
         + 100000 * tt'length(1) + 1000000 * tt'length(2);
  end process;
end architecture;
library ieee; use ieee.std_logic_1164.all; use work.p.all;
entity t is end entity;
architecture a of t is
  signal clk : std_logic := '0';
  signal x, y : std_logic_vector(3 downto 0) := "0000";
  signal m, h : mv(2 to 4)(7 downto 0) := (x"01", x"02", x"03");
  signal m2, h2 : mv(0 downto 0)(2 downto 0) := (others => "110");
  signal r : outr(i(b(15 downto 0)), d(0 to 2)(4 downto 0));
  signal e : mv(1 downto 0)(1 downto 0) := ("10", "00");
  signal v : ints(x(1 to 5)) := (x => (1, 2, 3, 0, 0));
  signal tt : mat(0 to 1, 3 downto 1) := (others => (others => '0'));
  signal ao : mv(1 to 3)(3 downto 0);
  signal t2 : mat(0 to 0, 0 to 1) := (others => (others => '1'));
  signal o, f, l, o2, f2, l2 : integer;
begin
  s : entity work.sh generic map (4, 4) port map (clk, x, y, ao);
  u1 : entity work.u port map (m, r, e, v, tt, h, o, f, l);
  u2 : entity work.u port map (m => m2, r => r, e(5) => "10", e(6) => "00", v.x => v.x(1 to 3),
    tt => t2, h => h2, o => o2, f => f2, l => l2);
  r.i.b <= x"ffff"; r.i.a <= "1010"; r.k <= '1'; r.d <= ("10000", "00000", "11111");
  process begin
    for i in 1 to 5 loop
      x <= std_logic_vector'(x(2 downto 0) & '1'); wait for 1 ns; clk <= '1'; wait for 1 ns;
      clk <= '0'; wait for 1 ns;
    end loop;
    assert y = "0111" and ao(1) = "1111" and ao(2) = "1111"
      and ao(3) = "0111" report to_string(y) severity failure;
    assert h(2) = x"fe" and h(4) = x"fc" and h2(0) = "001" severity failure;
    assert o = 3 and o2 = 3 and f = 1105 and f2 = 1105 severity failure;
    assert l = 3231683 report integer'image(l) severity failure;
    assert l2 = 2131631 report integer'image(l2) severity failure;
    v.x(4) <= 222; wait for 1 ns; assert o = 222 and o2 = 3 severity failure;
    wait;
  end process;
end architecture;
