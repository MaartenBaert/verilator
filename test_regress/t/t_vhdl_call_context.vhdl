-- DESCRIPTION: Verilator: defaults of parameters, and names and operands that something hides
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture test of t is
  constant C : unsigned(12 downto 5) := "01010110";
  type state_t is (idle, busy, done);

  -- A parameter has the bounds of its own type, also if it has the value of its default
  function pick(k : natural; a : unsigned(7 downto 0) := C) return std_logic is
  begin
    return a(k);
  end function;

  function is_busy(s : state_t) return boolean is
  begin
    return s = busy;
  end function;

  signal k : natural range 0 to 7 := 0;
begin
  process
    variable busy : state_t;  -- It hides the literal
    variable hits : natural;
  begin
    for i in 0 to 7 loop
      k <= i;
      wait for 1 ns;
      assert pick(k) = C(k + 5) and pick(i) = C(i + 5) severity failure;
      busy := state_t'val(k mod 3);
      assert is_busy(busy) = (k mod 3 = 1) severity failure;
    end loop;
    -- The right operand would fail where the left one gives the result
    hits := 0;
    for i in 0 to 5 loop
      if i /= 0 and 35 / i > k then
        hits := hits + 1;
      end if;
      if i mod 3 = 2 or state_t'pos(state_t'succ(state_t'val(i mod 3))) = 1 then
        hits := hits + 10;
      end if;
    end loop;
    assert hits = 44 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
