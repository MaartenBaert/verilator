-- DESCRIPTION: Verilator: VHDL null arrays in procedures, operators, generates and records
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Whatever takes an array takes one without elements

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
package p is
  constant nv : std_logic_vector(-1 downto 0) := (others => '1');
  constant ne : std_logic_vector := "";
  type rec is record a : std_logic_vector(0 downto 1); end record;
  type r2 is record x : rec; y : std_logic_vector(1 downto 0); z : unsigned(-1 downto 0);
  w : std_logic; end record;
  function cat(x, y : std_logic_vector) return std_logic_vector;
  procedure cp(x : in std_logic_vector; variable y : out std_logic_vector; z : inout integer);
  procedure cps(signal x : in std_logic_vector; signal y : out std_logic_vector);
end package;
package body p is
  function cat(x, y : std_logic_vector) return std_logic_vector is begin return x & y; end;
  procedure cp(x : in std_logic_vector; variable y : out std_logic_vector;
  z : inout integer) is begin y := x; z := z + x'length; end;
  procedure cps(signal x : in std_logic_vector;
  signal y : out std_logic_vector) is begin y <= not x; end;
end package body;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.p.all;
entity rp is generic (n : natural); port (r : in r2; q : out r2; u : in unsigned(n - 1 downto 0);
s : out unsigned(n downto 0); io : inout std_logic_vector(n - 1 downto 0); oe : in std_logic;
sel : in std_logic); end entity;
architecture a of rp is
  signal acc : signed(n - 1 downto 0);
  signal m : unsigned(2 * n - 1 downto 0);
  signal c, d : std_logic_vector(n - 1 downto 0);
begin
  q <= r;
  s <= ('0' & u) + 1;
  acc <= -signed(u) when sel = '1' else signed(not u);
  m <= u * u;
  io <= std_logic_vector(m(n - 1 downto 0)) when oe = '1' else (others => 'Z');
  with sel select c <= std_logic_vector(acc) when '1', std_logic_vector(u) when others;
  g : for i in u'range generate d(i) <= c(i) xor sel; end generate;
  g0 : if n = 0 generate assert d'length = 0 and acc'length = 0 severity failure; end generate;
  process begin wait for 3 ns;
  if n > 0 then assert d = (c xor (c'range => sel)) and (sel = '0' or c = "01") severity failure;
  end if; wait; end process;
end architecture;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.p.all;
entity t is end entity;
architecture a of t is
  signal r, q0, q2 : r2 := (x => (a => ""), y => "10", z => (others => '0'), w => '1');
  signal s0 : unsigned(0 downto 0); signal s2 : unsigned(2 downto 0);
  signal io0 : std_logic_vector(-1 downto 0); signal io2 : std_logic_vector(1 downto 0);
  signal oe, sel : std_logic := '0'; signal i : integer := 0;
  signal sg : std_logic_vector(3 downto 0) := "0011"; signal sn : std_logic_vector(3 downto 0);
  type m2 is array (natural range <>, natural range <>) of std_logic;
  signal mm : m2(0 to -1, 3 downto 0);
begin
  u0 : entity work.rp generic map (0) port map (r, q0, "", s0, io0, oe, sel);
  u2 : entity work.rp generic map (2) port map (r, q2, "11", s2, io2, oe, sel);
  cps(sg(3 downto 0), sn(3 downto 0));
  c1 : cps(sg(-1 downto 0), sn(0 downto 1));
  process
    variable e : std_logic_vector(-1 downto 0); variable z : integer := 0;
    variable b : std_logic_vector(3 downto 0) := "1111"; variable st : string(1 to 0);
    variable k : integer;
  begin
    wait for 1 ns;
    assert q0 = r and q2.y = "10" and q2.w = '1' and s0 = "1" and s2 = "100" severity failure;
    oe <= '1'; sel <= '1'; wait for 1 ns; assert io2 = "01" and io0'length = 0 severity failure;
    cp(e, e, z); assert z = 0 severity failure;
    cp(b(1 downto 0), b(3 downto 2), z); assert z = 2 severity failure;
    cp(b(-1 downto 0), e, z); assert z = 2 severity failure;
    assert cat(nv, b) = "1111" and cat(b, ne) = "1111" and cat(nv, ne) = "" severity failure;
    assert to_integer(to_unsigned(5, 0)) = 0 severity failure;
    assert resize(signed(e), 4) = "0000"
      and std_logic_vector(shift_right(unsigned(e), 2)) = e severity failure;
    assert nv'length = 0 and ne'length = 0 and nv = ne and st = "" and st & "ab" = "ab"
      and mm'length(1) = 0 and mm'length(2) = 4 severity failure;
    e := e and nv; e := (others => '1'); e := not e; e := e sll 1; e := b(3 downto 4);
    b := "10" & e & "01"; assert b = "1001" severity failure;
    b := e & "0110" & e; assert b = "0110" severity failure;
    b := std_logic_vector(resize(unsigned(e & '1'), 4)); assert b = "0001" severity failure;
    k := 0;
    for j in e'range loop k := k + 1; end loop;
    for j in b'low to b'low - 1 loop k := k + 1; end loop;
    assert k = 0 and sn = "1100" severity failure;
    case e is when "" => k := 5; when others => k := 6; end case; assert k = 5 severity failure;
    report "null '" & to_string(e) & "' '" & st & "'";
    wait;
  end process;
end architecture;
