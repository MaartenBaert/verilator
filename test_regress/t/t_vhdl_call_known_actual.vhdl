-- DESCRIPTION: Verilator: VHDL calls whose actuals are variables with a known value
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

-- Such a call is evaluated during elaboration. It must give what the same call gives for a signal
-- of that value.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity t;

architecture sim of t is
  type state is (idle, load, run, done);
  signal minus : integer := -3;
  signal st : state := done;
  signal yes : boolean := true;
  signal high : std_logic := '1';
  signal vec : std_logic_vector(7 downto 0) := x"96";

  function sign(v : integer) return integer is
  begin
    if v < 0 then
      return v * 3 - 7;
    end if;
    return v * 5 + 2;
  end function sign;

  function pick(s : state; b : boolean; l : std_logic) return integer is
  begin
    if b and l = '1' then
      return state'pos(s);
    end if;
    return state'pos(s) + 8;
  end function pick;

  -- It has to end during elaboration
  function depth(n : natural) return natural is
  begin
    if n <= 1 then
      return 1;
    end if;
    return depth(n / 2) + 1;
  end function depth;

  -- A constant in the body leaves the statements of the calls before it alone
  function ones(x : std_logic_vector) return natural is
    alias a : std_logic_vector(x'length - 1 downto 0) is x;
    constant m : natural := x'length / 2;
  begin
    if x'length = 0 then
      return 0;
    elsif x'length = 1 then
      if a(0) = '1' then
        return 1;
      end if;
      return 0;
    end if;
    return ones(a(x'length - 1 downto m)) + ones(a(m - 1 downto 0));
  end function ones;

  function empty(x : std_logic_vector) return std_logic_vector is
  begin
    if x'length = 0 then
      return "";
    end if;
    return x;
  end function empty;

  function scaled(a : integer) return integer is
    variable v : integer := 8;
    constant c : real := real((v * v) mod 25);
    constant d : real := real(a) * 1.5 + c;
  begin
    if d > 20.0 then
      return integer(c);
    end if;
    return integer(d * 4.0);
  end function scaled;

  -- A subtype may use an alias before it
  function flipped(x : std_logic_vector) return std_logic_vector is
    variable n : natural := 5;
    alias a : std_logic_vector(x'length - 1 downto 0) is x;
    subtype whole is std_logic_vector(a'range);
    alias m is n;
    subtype near is integer range m to m + 2;
    variable r : whole := a;
    variable k : near := m;
  begin
    r(k) := not r(k);
    return r;
  end function flipped;
begin
  process
    variable v : integer;
    variable s : state;
    variable b : boolean;
    variable l : std_logic;
    variable n : natural;
  begin
    wait for 1 ns;
    v := -3;
    assert sign(v) = -16 and sign(minus) = -16 severity failure;
    assert sign(v + 5) = 12 and sign(minus + 5) = 12 severity failure;
    for i in -2 to 1 loop
      v := i;
      assert sign(v) = sign(minus + 3 + i) severity failure;
    end loop;
    s := done;
    b := true;
    l := '1';
    assert pick(s, b, l) = 3 and pick(st, yes, high) = 3 severity failure;
    s := state'pred(s);
    b := not b;
    assert pick(s, b, l) = 10 and pick(st, not yes, high) = 11 severity failure;
    -- Not known after this
    if high = '1' then
      v := 4;
    end if;
    assert sign(v) = 22 severity failure;
    n := 9;
    assert depth(n) = 4 severity failure;
    vec(depth(n) + 1 downto depth(n)) <= "10";
    wait for 1 ns;
    assert vec = x"a6" severity failure;
    assert ones(vec) = 4 and ones("") = 0 and ones("1101") = 3 severity failure;
    assert ones("1101") + ones(vec) + ones("1") = 8 severity failure;
    assert empty(vec(-1 downto 0)) = "" and empty(vec) & empty("") = vec severity failure;
    assert scaled(minus + 5) = 68 and scaled(2) = 68 and scaled(minus + 13) = 14 severity failure;
    assert flipped(vec) = x"86" and flipped("00000000") = "00100000" severity failure;
    std.env.finish;
    wait;
  end process;
end architecture sim;
