-- DESCRIPTION: Verilator: one body evaluated during elaboration and run as statements
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Each function is called with constants as the bound of a subtype, where elaboration needs the
-- value, and with variables of the same values

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package p is
  type state is (idle, load, run, stop);
  type bytes is array (0 to 3) of unsigned(7 downto 0);
  type rec is record
    n : natural;
    b : std_logic_vector(3 downto 0);
    s : state;
    r : real;
  end record;
  function returns(a : natural; v : std_logic_vector) return natural;
  function loops(a : natural; v : std_logic_vector) return natural;
  function parts(a : natural; v : std_logic_vector) return natural;
  function calls(a : natural; v : std_logic_vector) return natural;
  function tests(a : natural; v : std_logic_vector) return natural;
end package;

package body p is
  -- Many early returns inside case, at several depths
  function returns(a : natural; v : std_logic_vector) return natural is
    variable s : state := state'val(a mod 4);
  begin
    case s is
      when idle =>
        if v(v'low) = '1' then
          return 1;
        elsif v(v'high) = '1' then
          return 2;
        end if;
      when load | run =>
        case a / 4 is
          when 0 => return 3;
          when 1 to 2 =>
            for i in v'range loop
              if v(i) = '0' then
                return 10 + i;
              end if;
            end loop;
          when others => null;
        end case;
        s := stop;
      when stop => return 4;
    end case;
    return 40 + state'pos(s);
  end function;

  function loops(a : natural; v : std_logic_vector) return natural is
    variable sum : natural := 0;
    variable k : natural := a;
  begin
    outer : for i in 0 to 5 loop
      for j in v'reverse_range loop
        next outer when j = i + 9;
        next when v(j) = '0';
        exit outer when sum > 150;
        sum := sum + i + j;
      end loop;
      sum := sum + 1;
    end loop;
    while k > 1 loop
      if k mod 2 = 0 then
        k := k / 2;
      else
        k := 3 * k + 1;
      end if;
      sum := sum + 1;
      exit when sum > 300;
    end loop;
    loop
      sum := sum + 7;
      exit when sum mod 5 = 0;
    end loop;
    for s in state loop
      if state'pos(s) = a mod 4 then
        sum := sum + 20 * state'pos(s);
      end if;
    end loop;
    return sum;
  end function;

  function parts(a : natural; v : std_logic_vector) return natural is
    constant low : natural := a mod 5;
    variable b : std_logic_vector(15 downto 0) := v;
    variable m : bytes := (1 => x"12", others => x"34");
    variable r : rec := (n => a, b => v(3 downto 0), s => run, r => 0.5);
    variable null_v : std_logic_vector(low - 1 downto low) := (others => '1');
    alias top : std_logic_vector(0 to 7) is b(15 downto 8);
  begin
    top(a mod 8) := not top(a mod 8);
    b(low + 3 downto low) := r.b;
    m(a mod 4)(6 downto 3) := unsigned(top(2 to 5));
    m(3)(a mod 8) := '1';
    r.b := std_logic_vector(m(a mod 4)(7 downto 4));
    r.r := r.r * 3.0 + real(a);
    b(0 downto 1) := null_v(low - 1 downto low);
    r.n := r.n + to_integer(unsigned(r.b)) + integer(r.r + 0.25);
    return r.n + to_integer(unsigned(top)) + to_integer(m(0) xor m(1) xor m(2) xor m(3))
      + to_integer(unsigned(b(7 downto 0)));
  end function;

  function calls(a : natural; v : std_logic_vector) return natural is
    variable total : natural := a;
    variable b : std_logic_vector(v'range) := v;
    variable first, second : natural := 0;
    -- Bounds and direction come from the value that is returned
    function part(q : std_logic_vector; upper : boolean) return std_logic_vector is
    begin
      if upper then
        return q(q'high downto q'high - 3);
      end if;
      return q(q'low + 3 downto q'low);
    end function;
    -- Ends on the length
    function ones(q : std_logic_vector) return natural is
      alias z : std_logic_vector(q'length - 1 downto 0) is q;
    begin
      if q'length = 1 then
        if z(0) = '1' then
          return 1;
        end if;
        return 0;
      end if;
      return ones(z(q'length - 1 downto q'length / 2)) + ones(z(q'length / 2 - 1 downto 0));
    end function;
    -- Changes a variable of the enclosing body, and returns early
    procedure step(n : in natural; x : inout natural; y : out natural) is
    begin
      y := n;
      total := total + 1;
      if n mod 2 = 0 then
        x := x + n;
        return;
      end if;
      y := x;
      x := x + 1;
    end procedure;
    constant q : std_logic_vector := part(v, a > 5);
    procedure flip(z : inout std_logic_vector) is
    begin
      z(z'low) := not z(z'low);
    end procedure;
  begin
    step(a, first, second);
    step(second, total, first);
    flip(b);
    flip(b(7 downto 4));
    for i in q'range loop
      total := total + i;
    end loop;
    return total + 2 * first + 3 * second + ones(b)
      + to_integer(unsigned(part(b, true)) xor unsigned(part(b, false)));
  end function;

  -- The right operand is not evaluated if the left one decides
  function tests(a : natural; v : std_logic_vector) return natural is
    variable sum : natural := 0;
  begin
    if a < 9 and v(a mod 9) = '1' then
      sum := sum + 1;
    end if;
    if a > 8 or v(a mod 9) = '0' then
      sum := sum + 2;
    end if;
    if a < 9 nand v(a mod 9) = '1' then
      sum := sum + 4;
    end if;
    if not (a > 8 nor v(a mod 9) = '0') then
      sum := sum + 8;
    end if;
    if (a > 3 xor v(0) = '1') and (a /= 7 or v(1) = '1') then
      sum := sum + 16;
    end if;
    return sum;
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.p.all;

entity check is
  generic (a : natural; v : std_logic_vector(15 downto 0));
end entity;

architecture rtl of check is
  subtype s0 is bit_vector(returns(a, v) downto 0);
  subtype s1 is bit_vector(loops(a, v) downto 0);
  subtype s2 is bit_vector(parts(a, v) downto 0);
  subtype s3 is bit_vector(calls(a, v) downto 0);
  subtype s4 is bit_vector(tests(a, v) downto 0);
begin
  process
    variable k : natural := 0;
    variable w : std_logic_vector(15 downto 0) := (others => '0');
  begin
    wait for 1 ns;
    k := k + a;
    w := w xor v;
    assert returns(k, w) = s0'high report "returns" severity failure;
    assert loops(k, w) = s1'high report "loops" severity failure;
    assert parts(k, w) = s2'high report "parts" severity failure;
    assert calls(k, w) = s3'high report "calls" severity failure;
    assert tests(k, w) = s4'high report "tests" severity failure;
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture rtl of t is
begin
  values : for i in 0 to 15 generate
    u : entity work.check
      generic map (a => i, v => std_logic_vector(to_unsigned((i * 16#3a5f# + 16#1234#) mod 65536, 16)));
  end generate;
  process
  begin
    wait for 2 ns;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
