-- DESCRIPTION: Verilator: VHDL port map with nested and two-dimensional formals
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Each part of a port may have an actual of its own (IEEE 1076-2008 6.5.7.1)

library ieee; use ieee.std_logic_1164.all;
package p is
  type en is (idle, run, stop);
  type m1 is array (0 to 1) of std_logic_vector(1 downto 0);
  type m2 is array (natural range <>, natural range <>) of en;
  type m2c is array (1 downto 0, 0 to 2) of std_logic;
  type inner is record lo : std_logic_vector(3 downto 0); k : integer; end record;
  type ia is array (natural range <>) of integer;
  type rec is record a : inner; v : ia(0 to 2); e : en; m : m1; end record;
end package;
library ieee; use ieee.std_logic_1164.all; use work.p.all;
entity s is
  port (x : in m1; y : in m2(0 to 1, 0 to 1); z : in m2c; r : in rec; xo : out m1; zo : out m2c;
  ro : out rec; n : out integer);
end entity;
architecture a of s is
begin
  xo(0) <= x(1); xo(1) <= x(0);
  process (all) begin
    for i in z'range(1) loop for j in z'range(2) loop zo(i, j) <= not z(1 - i, j); end loop;
    end loop;
    ro <= r; ro.a.k <= r.a.k + 1; ro.v(1) <= r.v(0) + r.v(2);
    n <= en'pos(y(0, 0)) + 10 * en'pos(y(0, 1)) + 100 * en'pos(y(1, 0)) + 1000 * en'pos(y(1,
      1)) + 10000 * y'length(2);
  end process;
end architecture;
library ieee; use ieee.std_logic_1164.all; use work.p.all;
entity t is end entity;
architecture a of t is
  signal a0, a1, b0, b1 : std_logic := '0';
  signal w, o : std_logic_vector(1 downto 0);
  signal e0 : en := run; signal e1 : en := stop;
  signal zz, z1 : std_logic_vector(2 downto 0);
  signal zq : std_logic_vector(5 downto 0);
  signal lo : std_logic_vector(3 downto 0) := x"9";
  signal k, k1, n, v1 : integer; signal i5 : integer := 5;
  signal va : ia(0 to 2); signal lx : std_logic_vector(3 downto 0); signal er : en; signal mq : m1;
begin
  u : entity work.s port map (
    x(0)(0) => a0, x(0)(1) => a1, x(1) => w,
    y(0, 0) => e0, y(0, 1) => e1, y(1, 0) => idle, y(1, 1) => e0,
    z(1, 0) => '1', z(1, 1) => a0, z(1, 2) => a1, z(0, 0) => zz(0), z(0, 1) => zz(1), z(0,
      2) => zz(2),
    r.a.lo(3 downto 2) => lo(1 downto 0), r.a.lo(1 downto 0) => lo(3 downto 2), r.a.k => k,
    r.v(0) => i5, r.v(1 to 2) => (7, 8), r.e => stop, r.m(0) => w, r.m(1)(1) => a1, r.m(1)(0) => a0,
    xo(1)(1) => b1, xo(1)(0) => b0, xo(0) => o,
    zo(1, 0) => zq(5), zo(1, 1) => zq(4), zo(1, 2) => zq(3), zo(0, 0) => zq(2), zo(0, 1) => zq(1),
      zo(0, 2) => zq(0),
    ro.a.k => k1, ro.a.lo => lx, ro.v => va, ro.e => er, ro.m(0) => mq(1), ro.m(1) => mq(0),
      n => n);
  k <= 41;
  process begin
    a0 <= '1'; w <= "10"; zz <= "110";
    wait for 1 ns;
    assert b1 = '0' and b0 = '1' and o = "10" severity failure;
    assert n = 21021 - 0 report integer'image(n) severity failure;
    assert zq = "100001" report to_string(zq) severity failure;
    assert k1 = 42 and lx = "0110" severity failure;
    assert va = (5, 13, 8) and er = stop severity failure;
    assert mq(1) = "10" and mq(0) = "01" severity failure;
    wait;
  end process;
end architecture;
