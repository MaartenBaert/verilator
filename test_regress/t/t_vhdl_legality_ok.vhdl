-- DESCRIPTION: Verilator: VHDL forms close to the ones the legality rules refuse
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

package helpers is
  function twice(a : integer) return integer;
  procedure bump(signal x : inout integer);
end package helpers;

package body helpers is
  function twice(a : integer) return integer is
  begin
    return 2 * a;
  end function twice;
  procedure bump(signal x : inout integer) is
  begin
    x <= x + 1;
  end procedure bump;
end package body helpers;

use work.helpers.all;

entity t is
begin
  watch : process
  begin
    assert true;
    wait;
  end process watch;
end entity t;

architecture a of t is
  type rec_t is record f, g : integer; end record rec_t;
  type pair_t is (p, q);
  signal s, u : integer := 0;
  signal v : bit_vector(3 downto 0) := "0000";
  constant width : integer := 4;

  function "and"(l, r : pair_t) return pair_t is
  begin
    return l;
  end function "AND";

  -- Attribute bounds and constants are no references a pure function may not make
  function bounds return integer is
    variable q : rec_t := (f => 0, g => 0);
  begin
    q := (f => v'length, g => width);
    return q.f + q.g + v'high;
  end function bounds;

  procedure drive(signal o : out bit_vector(3 downto 0); k : integer) is
    procedure one(signal b : out bit) is
    begin
      b <= '1';
    end procedure one;
  begin
    one(o(0));
    one(b => o(3));
  end procedure drive;

  procedure early(n : integer; variable r : out integer) is
  begin
    r := 0;
    case n is
      when 0 => return;
      when 1 => r := 10;
      when others => r := 20;
    end case;
  end procedure early;
begin
  blk : block is
    signal inner : integer := 0;
  begin
    inner <= s;
  end block blk;

  gen : for k in 0 to 1 generate
  end generate gen;

  choose : if width = 4 generate
  else generate
  end generate choose;

  drive(v, 0);

  main : process
    variable s : integer := 0;  -- Hides the signal of the same name
    variable r : integer := 0;
    variable m, n : bit;
    alias rl : integer is r;
  begin
    s := 5;
    rl := s;
    assert r = 5 report "alias" severity failure;
    (m, n) := bit_vector'("10");
    assert m = '1' and n = '0' report "aggregate target" severity failure;
    early(0, r);
    assert r = 0 report "return" severity failure;
    early(1, r);
    assert r = 10 report "return" severity failure;
    assert bounds = 11 report "pure" severity failure;
    assert twice(4) = 8 report "package" severity failure;
    for i in 0 to 1 loop
      r := r + i;
    end loop;
    assert r = 11 report "loop" severity failure;
    wait for 1 ns;
    assert v = "1001" report "out parameter" severity failure;
    bump(u);
    wait for 1 ns;
    assert u = 1 report "inout signal" severity failure;
    lbl : if r > 0 then
      cas : case r is
        when others => null;
      end case cas;
    end if lbl;
    lop : while r > 0 loop
      r := 0;
    end loop lop;
    report "*-* All Finished *-*";
    wait;
  end process main;
end architecture a;
