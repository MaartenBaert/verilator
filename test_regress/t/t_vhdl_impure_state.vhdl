-- DESCRIPTION: Verilator: impure functions that change a variable of the process, once per call and in order
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is end entity;

architecture rtl of t is
  type arr_t is array (0 to 3) of integer;
  signal clk : std_logic := '0';
  signal q, sel : integer := 0;
  signal en : boolean := false;
  signal level, runs : integer := 0;
begin
  clocked : process (clk)
    variable s : integer := 0;
    impure function nx return integer is
    begin
      s := s + 1;
      return s;
    end function;
  begin
    if rising_edge(clk) and (nx > 1) then
      q <= nx;
    end if;
  end process;
  -- What the function changes is no signal, so it does not run the process again
  every : process (all)
    variable s : integer := 0;
    impure function nx return integer is
    begin
      s := s + 1;
      return s;
    end function;
  begin
    runs <= level * 100 + nx + s * 10;
  end process;
  process
    variable s, a, b, n : integer := 0;
    variable arr : arr_t := (10, 20, 30, 40);
    variable v : bit_vector(1 to 3);
    variable l : boolean;
    variable bits : bit_vector(7 downto 0);
    constant ones : bit_vector(7 downto 0) := x"FF";
    -- Returns the new count
    impure function nx return integer is
    begin
      s := s + 1;
      return s;
    end function;
    -- Reads its actual after the change
    impure function add(x : integer) return integer is
    begin
      s := s + 10;
      return x + s;
    end function;
    function pick(first, low, high : integer) return integer is
    begin
      return first * 100 + low * 10 + high;
    end function;
    impure function twice return integer is
      variable first : integer := nx;
      constant second : integer := nx;
    begin
      if first > 100 then
        return nx;
      end if;
      return first * 100 + second * 10 + nx;
    end function;
    impure function yes return boolean is
    begin
      s := s + 1;
      return true;
    end function;
    impure function bitval return bit is
    begin
      arr(0) := arr(0) + 1;
      return '1';
    end function;
    procedure step(x : integer; y : out integer) is
    begin
      s := s + 1;
      y := x;
      if nx > 1000 then
        s := 0;
      elsif yes then
        s := s + 100;
      end if;
      case nx is
        when 5 => s := 0;
        when others => s := s + 1000;
      end case;
    end procedure;
    procedure later(x : integer; y : out integer) is
      variable unused : integer;
    begin
      unused := nx;
      y := x;
    end procedure;
    procedure swap(x : integer; y : inout integer) is
    begin
      y := 1;
      y := y + x;
    end procedure;
    procedure check(expected : integer; what : string) is
    begin
      assert s = expected report what & " " & integer'image(s) severity failure;
      s := 0;
    end procedure;
  begin
    wait for 1 ns;
    assert runs = 11 severity failure;
    level <= 1;
    wait for 1 ns;
    assert runs = 122 severity failure;
    a := nx;
    a := a + nx;
    check(2, "plain");
    assert a = 3 severity failure;
    -- Operands from left to right
    s := 5;
    a := s + nx;
    b := nx - s;
    check(7, "operands");
    assert a = 11 and b = 0 severity failure;
    a := nx * 10 + nx;
    check(2, "two calls");
    assert a = 12 severity failure;
    -- An actual is evaluated before the body runs
    s := 1;
    a := add(s);
    b := add(nx);
    check(22, "actuals");
    assert a = 12 and b = 34 report integer'image(b) severity failure;
    a := pick(s, high => nx, low => nx);
    l := maximum(nx, nx) > nx;
    check(5, "named actuals");
    assert a = 12 and not l severity failure;
    a := twice;
    check(3, "nested");
    assert a = 123 severity failure;
    -- Index, aggregate and element target
    a := arr(nx) + arr(nx);
    arr := (nx, nx, s, nx);
    check(5, "index and aggregate");
    assert a = 50 and arr = (3, 4, 4, 5) severity failure;
    arr := (3, 4, 4, 5);
    arr(1) := arr(0) + nx;
    check(1, "element");
    assert arr(1) = 4 severity failure;
    -- Only the branch taken, and only the conditions before it, run
    if en and yes then
      a := 1;
    elsif nx = 1 then
      a := 2;
    elsif yes then
      a := 3;
    end if;
    check(1, "if");
    assert a = 2 severity failure;
    l := (en or yes) and (not en or yes);
    check(1, "short circuit");
    assert l severity failure;
    l := (en nand yes) nor yes;
    check(0, "nand");
    assert not l severity failure;
    v := (bitval and '1') & (v(1) and bitval) & (bitval xor bitval);
    check(0, "bits");
    assert v = "100" and arr(0) = 6 report integer'image(arr(0)) severity failure;
    case nx + nx is
      when 3 => a := nx;
      when others => a := 0;
    end case;
    check(3, "case");
    assert a = 3 severity failure;
    n := 0;
    while nx < 5 loop
      n := n + 1;
    end loop;
    check(5, "while");
    assert n = 4 severity failure;
    n := 0;
    for i in 1 to 10 loop
      next when i = 2;
      exit when nx = 4;
      n := n + i;
    end loop;
    check(4, "exit");
    assert n = 8 severity failure;
    for i in nx to nx + 2 loop
      n := n + i;
    end loop;
    check(2, "loop bounds");
    assert n = 8 + 1 + 2 + 3 + 4 severity failure;
    assert nx = 1 report "assert" & integer'image(nx) severity failure;
    check(1, "assert");
    a := nx when en else nx + 1 when nx = 1 else nx;
    check(2, "conditional");
    assert a = 3 severity failure;
    s := 3;
    sel <= s when nx = 4 else 0;
    step(s, a);
    check(1108, "procedure");
    assert a = 4 severity failure;
    -- A condition or a selector changes the bound of a slice after it
    s := 1;
    bits := x"00";
    if nx = 2 then
      bits(s downto 0) := ones(s downto 0);
    end if;
    assert bits = x"07" severity failure;
    case nx is
      when 3 => bits(s + 1 downto 0) := ones(s + 1 downto 0);
      when others => null;
    end case;
    assert bits = x"1F" severity failure;
    check(3, "slice bounds");
    s := 3;
    later(s, a);
    check(4, "read later");
    assert a = 3 severity failure;
    s := 7;
    swap(s, s);
    check(8, "same actual");
    -- An expression of the element type is evaluated for each element (IEEE 1076-2008
    -- 9.3.3.3), as GHDL does; NVC evaluates it once
    arr := (nx, others => nx);
    check(4, "others");
    assert arr = (1, 2, 3, 4) severity failure;
    arr := (others => nx);
    check(4, "only others");
    assert arr = (1, 2, 3, 4) severity failure;
    arr := (0 to 2 => nx, 3 => 9);
    check(3, "range");
    assert arr = (1, 2, 3, 9) severity failure;
    std.env.finish;
    wait;
  end process;
end architecture;
