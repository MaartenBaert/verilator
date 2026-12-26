-- DESCRIPTION: Verilator: VHDL objects of types with unconstrained elements
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A constraint, an initial value or an actual gives the index ranges of the elements

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
package p is
  type sv is array (natural range <>) of std_logic_vector;
  type fx is array (0 to 2) of std_logic_vector;
  type rs is record s : string; n : integer; end record;
  type rv is record a : std_logic_vector; b : sv; end record;
  type offsets is array (natural range <>) of natural;
  type coll is record offset : offsets; end record;
  function app(x : coll; v : natural) return coll;
  procedure mark(r : inout rs);
end package;
package body p is
  function app(x : coll; v : natural) return coll is begin return (offset => x.offset & v); end;
  procedure mark(r : inout rs) is variable rr : r'subtype; begin
    rr := r; for i in rr.s'range loop if rr.s(i) = 'b' then rr.s(i) := 'X'; end if; end loop;
    rr.n := rr.n + rr.s'length; r := rr; end;
end package body;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.p.all;
entity t is generic (w : integer := 5; z : natural := 0); end entity;
architecture a of t is
  signal f : fx(open)(w - 1 downto 0) := (others => (others => '0'));
  signal g : fx(open)(z - 1 downto 0);
  subtype rv5 is rv(a(w - 1 downto 0), b(0 to 1)(2 downto 0));
  signal r : rv5 := (a => (others => '1'), b => (others => "101"));
  signal r0 : rv(a(z - 1 downto 0), b(0 to z - 1)(2 downto 0));
  constant init : coll(offset(0 to -1)) := (offset => (others => 0));
  constant one : coll := app(init, 7); constant two : coll := app(one, 9);
  constant ks : sv := (0 => "001", 1 => "110"); constant kp : sv := ("0110", "1001", "1111");
  function par(s : std_logic_vector) return std_logic is constant c : std_logic_vector := s;
  variable q : std_logic := '0';
  begin for i in c'range loop q := q xor c(i); end loop; return q xor c(c'left); end;
  function tot(s : sv) return integer is constant c : sv := s; variable n : integer := 0;
  begin for i in c'range loop n := n + to_integer(unsigned(c(i))) * (i + 1); end loop; return n;
  end;
begin
  process
    variable v : rs(s(1 to 3)) := (s => "abc", n => 1);
    variable m : rv5;
  begin
    f(1) <= "10011"; wait for 1 ns;
    assert f = (0 => "00000", 1 => "10011", 2 => "00000") and f(1)(4) = '1' and f(0)'length = 5
      and g'length = 3 and g(1)'length = 0 severity failure;
    mark(v); assert v.s = "aXc" and v.n = 4 severity failure;
    v.s := "bbb"; mark(v); assert v.s = "XXX" and v.n = 7 severity failure;
    assert one.offset'length = 1 and two.offset'length = 2 and two.offset(0) = 7
      and two.offset(1) = 9 severity failure;
    assert ks(1)(0 to 1) = "11" and kp'length = 3 and kp(1)(3) = '1'
      and kp(0) = "0110" severity failure;
    assert par("1101") = '0' and par(f(1)) = '0' and par(f(1)(4 downto 1)) = '1' severity failure;
    assert tot(ks) = 13 and tot(kp) = 6 + 18 + 45 and tot(r.b) = 15 severity failure;
    m := r; m.b(1) := "010"; r <= m; wait for 1 ns;
    assert r.b(0) = "101" and r.b(1) = "010" and r.a = "11111" and r0.a'length = 0
      and r0.b'length = 0 severity failure;
    wait;
  end process;
end architecture;
