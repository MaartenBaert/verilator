-- DESCRIPTION: Verilator: bounds that are only known at run time, and operators that the source declares
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package runtime_bounds_pkg is
  signal state : integer := 0;
  impure function current(i : integer) return integer;
  function by_default(i : integer := state) return integer;
end package;

package body runtime_bounds_pkg is
  impure function current(i : integer) return integer is begin return state + i; end function;
  function by_default(i : integer := state) return integer is begin return i; end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;

entity t is end entity;

architecture rtl of t is
  subtype v32_t is std_logic_vector(31 downto 0);
  constant X : v32_t := x"9D2C5680";
  type own_t is range -100 to 100;

  procedure check(name : string; got, expected : integer) is
  begin
    assert got = expected
      report name & ": " & integer'image(got) & " instead of " & integer'image(expected) severity failure;
  end procedure;

  -- Constants that take their bounds from their value
  function low_of(s : std_logic_vector) return integer is
    constant c : std_logic_vector := s;
  begin return c'low; end function;
  function low_converted(s : std_logic_vector) return integer is
    constant c : unsigned := unsigned(s);
    constant d : std_logic_vector := std_logic_vector(c);
  begin return 100 * c'low + d'low; end function;
  function low_qualified(s : std_logic_vector) return integer is
    constant c : std_logic_vector := std_logic_vector'(s);
  begin return c'low; end function;
  function select_all(s : std_logic_vector) return integer is
    constant c : std_logic_vector := s;
    variable n : integer := 0;
  begin
    for i in s'range loop
      if c(i) = '1' then n := n + i; end if;
    end loop;
    return n;
  end function;

  signal clk : std_logic := '0';
begin
  clk <= not clk after 5 ns when now < 100 ns;

  bounds : process
    variable p, n, a : integer := 0;
    variable v : v32_t := X;

    -- Declarations that count from a variable, which changes afterwards
    procedure subtypes is
      subtype b_t is integer range p to p + 3;
      subtype s_t is std_logic_vector(p + 3 downto p);
      variable s : b_t;
      variable w : s_t := (others => '0');
    begin
      p := p + 10;
      check("low", b_t'low, 5); check("high", b_t'high, 8); check("default", s, 5);
      check("array", 100 * s_t'left + w'right, 805);
      n := 0;
      for i in b_t loop n := 10 * n + i; end loop;
      check("loop", n, 5678);
      n := 0;
      for i in 0 to 31 loop
        if i >= b_t'low and i <= b_t'high then n := n + i; end if;
      end loop;
      check("compare", n, 26);
    end procedure;

    procedure changed_loop(o : out integer; k : integer) is
    begin
      o := k; n := 0;
      for i in o to o + 1 loop o := 0; n := 10 * n + i; end loop;
    end procedure;

    procedure across_wait is
      variable w : std_logic_vector(work.runtime_bounds_pkg.state + 3
                                    downto work.runtime_bounds_pkg.state) := x"4";
    begin
      wait until rising_edge(clk);
      work.runtime_bounds_pkg.state <= 7;
      wait until rising_edge(clk);
      check("signal", w'low, 2); check("element", to_integer(unsigned'("" & w(w'low + 2))), 1);
    end procedure;
  begin
    p := 5; subtypes;
    p := 5; check("constant", low_of(v(p + 3 downto p)), 5);
    check("converted", low_converted(v(p + 3 downto p)), 505);
    check("qualified", low_qualified(v(p + 3 downto p)), 5);
    check("elements", select_all(v(p + 6 downto p)), 7 + 9 + 10);
    changed_loop(a, p); check("out", n, 56);
    work.runtime_bounds_pkg.state <= 2; wait until rising_edge(clk);
    across_wait;
    -- A function of a signal is another value after a wait
    a := work.runtime_bounds_pkg.current(1); n := work.runtime_bounds_pkg.by_default;
    work.runtime_bounds_pkg.state <= 3; wait until rising_edge(clk);
    p := work.runtime_bounds_pkg.current(1);
    check("impure", 10 * a + p, 84); check("by default", work.runtime_bounds_pkg.by_default + n, 10);
    wait;
  end process;

  operators : process
    variable calls, n : integer := 0;
    variable a, b : own_t := 3;
    variable i, j : integer := 10000001;
    function "="(l, r : own_t) return boolean is begin return false; end function;
    impure function "abs"(l : own_t) return integer is
    begin calls := calls + 1; return calls; end function;
    impure function "-"(l, r : own_t) return integer is
    begin calls := calls + 1; return 10 * calls; end function;
  begin
    if a = a then n := 1; end if;
    check("relation", n, 0);
    n := abs a; n := 10 * n + abs a;
    check("unary", n, 12);
    if integer'(a - b) = integer'(a - b) then n := 0; end if;
    check("sum", 100 * n + calls, 1204);
    if integer(real(i) * 0.0000001) = integer(real(j) * 0.0000002) then n := 0; end if;
    check("literal", n, 12);
    wait for 95 ns;
    write(output, "*-* All Finished *-*" & LF);
    std.env.finish;
  end process;
end architecture;
