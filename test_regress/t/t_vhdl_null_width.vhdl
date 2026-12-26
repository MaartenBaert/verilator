-- DESCRIPTION: Verilator: VHDL null arrays in memories, records, functions and unconstrained ports
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- One entity at widths 0, 1 and 4, and ports that take a null range from their actual

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
package p is
  type sv is array (natural range <>) of std_logic_vector;
  type rt is record u : std_logic_vector; k : std_logic; end record;
end package;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.p.all;
entity unc is
  port (x : in std_logic_vector; r : in rt; y : out std_logic_vector; len : out integer;
  lo : out integer);
end entity;
architecture a of unc is
  signal s : std_logic_vector(x'range);
begin
  s <= not x;
  y <= s;
  len <= x'length + 10 * s'length + 100 * r.u'length;
  lo <= x'right;
end architecture;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity g is
  generic (n : natural; r : std_logic_vector := "");
  port (clk : in std_logic; wa, ra : in unsigned(1 downto 0);
        d : in std_logic_vector(3 downto 0); u : in std_logic_vector(n - 1 downto 0);
        q : out std_logic_vector(3 downto 0); v : out std_logic_vector(n - 1 downto 0);
        ok : out boolean);
end entity;
architecture a of g is
  subtype word is std_logic_vector(n + 3 downto 0);
  type mem_t is array (0 to 3) of word;
  type side_t is array (0 to 3) of std_logic_vector(n - 1 downto 0);
  type rec is record
    data : std_logic_vector(3 downto 0);
    user : std_logic_vector(n - 1 downto 0);
    last : std_logic;
  end record;
  type recs is array (0 to 1) of rec;
  constant zero : rec := (data => "0000", user => (others => '0'), last => '0');
  constant ones : std_logic_vector(n - 1 downto 0) := (others => '1');
  signal mem : mem_t := (others => (others => '0'));
  signal side : side_t := (others => (others => '0'));
  signal st : rec := zero;
  signal rr : recs := (others => zero);
  function f(x : std_logic_vector) return std_logic_vector is
    variable t : std_logic_vector(x'range) := x;
  begin
    for i in t'range loop t(i) := not t(i); end loop;
    return t;
  end function;
  function hd(x : std_logic_vector; c : integer) return std_logic_vector is
  begin
    return x(c - 1 downto 0);
  end function;
begin
  process (clk)
    variable t : rec;
  begin
    if rising_edge(clk) then
      mem(to_integer(wa)) <= u & d;
      side(to_integer(wa)) <= u;
      t := (data => d, user => u, last => '1');
      st <= t;
      rr(0) <= t;
      rr(1) <= rr(0);
    end if;
  end process;
  q <= mem(to_integer(ra))(3 downto 0);
  v <= side(to_integer(ra));
  process (all)
    variable e : boolean; variable x8 : std_logic_vector(7 downto 0);
  begin
    e := true;
    if st.last = '1' then
      e := e and st.user = u and f(u) = not u and f(f(u)) = u and st = rr(0);
      e := e and hd(d, n) = d(n - 1 downto 0);
      e := e and hd(mem(1), 4) = d;
      x8 := (others => '0'); x8(n + 3 downto 0) := d & u;
      e := e and x8(n + 3 downto 0) = (st.data & st.user);
      e := e and (u xor u) = (n - 1 downto 0 => '0');
      e := e and (u or ones) = ones and (and ones) = '1';
      e := e and ones'length = n and side(1)'length = n;
      e := e and resize(unsigned(u), 8) = unsigned(std_logic_vector'((7 downto n => '0') & u));
      e := e and to_integer(unsigned(ones)) = 2 ** n - 1;
      e := e and r'length = n;
      if n = 0 then
        e := e and (or u) = '0' and (xor u) = '0' and (nand u) = '0' and (nor u) = '1';
        e := e and u = "" and "" = u and u < d and not (u > d) and u <= u;
        e := e and not (shift_left(unsigned(u), 1) = 0) and not (unsigned(u) + 1 = unsigned(u));
      end if;
    end if;
    ok <= e;
  end process;
end architecture;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.p.all;
entity t is end entity;
architecture a of t is
  signal clk : std_logic := '0';
  signal wa, ra : unsigned(1 downto 0) := "01";
  signal d, q0, q1, q4 : std_logic_vector(3 downto 0) := "0110";
  signal u0, v0 : std_logic_vector(-1 downto 0);
  signal u1, v1 : std_logic_vector(0 downto 0) := "1";
  signal u4, v4 : std_logic_vector(3 downto 0) := "1001";
  signal o0, o1, o4 : boolean;
  signal z0 : std_logic_vector(4 downto 5); signal z3 : std_logic_vector(5 downto 3);
  signal r0 : rt(u(-1 downto 0)); signal r3 : rt(u(2 downto 0));
  signal y0 : std_logic_vector(-1 downto 0); signal y3 : std_logic_vector(2 downto 0);
  signal y7 : std_logic_vector(6 downto 0);
  signal l0, l3, h0, h3, l5, h5 : integer;
begin
  g0 : entity work.g generic map (0, "") port map (clk, wa, ra, d, u0, q0, v0, o0);
  g1 : entity work.g generic map (1, "1") port map (clk, wa, ra, d, u1, q1, v1, o1);
  g4 : entity work.g generic map (4, "1010") port map (clk, wa, ra, d, u4, q4, v4, o4);
  c0 : entity work.unc port map (z0, r0, y0, l0, h0);
  c3 : entity work.unc port map (z3, r3, y3, l3, h3);
  c5 : entity work.unc port map (d(3 downto 4), r3, y7(1 downto 2), l5, h5);
  z3 <= "101";
  process begin
    wait for 1 ns; clk <= '1'; wait for 1 ns;
    assert q0 = "0110" and q1 = "0110" and q4 = "0110" severity failure;
    assert v0 = u0 and v1 = "1" and v4 = "1001" severity failure;
    assert o0 severity failure; assert o1 severity failure; assert o4 severity failure;
    assert l0 = 0 and l3 = 333
      and l5 = 300
        severity failure;
    assert h0 = 5 and h3 = 3 and h5 = 4 severity failure;
    assert y3 = "010" severity failure;
    wait;
  end process;
end architecture;
