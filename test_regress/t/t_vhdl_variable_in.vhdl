-- DESCRIPTION: Verilator: VHDL variable parameter of mode in passed on to another one
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture sim of t is
begin
  process
    type arr_t is array (natural range <>) of signed(7 downto 0);

    procedure inner(variable q : out signed; variable a : in signed) is
    begin
      q := shift_right(a, 1);
    end procedure;
    procedure outer(variable q : out signed; variable a : in signed) is
    begin
      inner(q, a);
    end procedure;
    procedure add(variable q : inout integer; variable a : in integer; variable b : in arr_t) is
    begin
      -- The copy of a keeps its value when q is the same variable
      q := q + 1;
      q := q + a + to_integer(b(b'low));
    end procedure;
    procedure add_outer(variable q : inout integer; variable a : in integer;
                        variable b : in arr_t) is
    begin
      add(q, a, b);
    end procedure;
    -- The actual may be a conversion of a variable
    function twice(x : integer) return integer is
    begin
      return 2 * x;
    end function;
    procedure to_int(variable q : out integer; variable a : in integer;
                     variable b : in std_logic_vector(7 downto 0)) is
    begin
      q := a + to_integer(unsigned(b));
    end procedure;
    variable v : signed(7 downto 0);
    variable w : signed(7 downto 0);
    variable m : arr_t(1 to 3);
    variable i : natural;
    variable k : integer;
  begin
    v := to_signed(-20, 8);
    outer(w, v);
    assert w = -10 severity failure;
    m := (others => to_signed(44, 8));
    i := 2;
    wait for 1 ns;
    outer(w, m(i));
    assert w = 22 severity failure;
    k := 10;
    add_outer(k, k, m);
    assert k = 65 severity failure;
    v := to_signed(5, 8);
    to_int(k, twice(k), std_logic_vector(v));
    assert k = 135 severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
