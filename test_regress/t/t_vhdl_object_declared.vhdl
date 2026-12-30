-- DESCRIPTION: Verilator: an object is the one that its declaration makes visible
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package k is
  type state is (idle, run, done);
  constant n : integer := 40;
  constant b : std_logic_vector(7 downto 0) := "10100101";
  alias high : std_logic_vector(3 downto 0) is b(7 downto 4);
  constant later : integer;
  signal s : std_logic_vector(7 downto 0) := x"5a";
  alias low : std_logic_vector(3 downto 0) is s(3 downto 0);
end package;

package body k is
  constant hidden : integer := 11;
  constant later : integer := hidden + n;
end package body;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture sim of t is
  constant n : integer := 8;
  signal sum : integer := 0;
  signal blk_first, blk_n, blk_width : integer := 0;

  -- A parameter with the name of a literal
  function negated(true : boolean) return boolean is
  begin
    return not true;
  end function;

  -- A variable, a loop variable and a constant of one name, each in its scope
  function nested(i : integer) return integer is
    variable total : integer := i;
    constant idle : integer := 1000;
  begin
    for i in 1 to 3 loop
      for n in i to 3 loop
        total := total + n;
      end loop;
      total := total + n;
    end loop;
    return total + idle + i;
  end function;

  -- Constants of one name with bounds from each other
  function widths return integer is
    constant w : integer := n + 1;
    function inner return integer is
      constant old : integer := w;
      constant w : integer := old * 2;
      variable v : std_logic_vector(w - 1 downto 0);
    begin
      return v'length * 100 + old;
    end function;
  begin
    return inner + w;
  end function;
begin
  -- The outer constant is read before the declaration that hides it, whose value makes a type
  blk : block
    constant first : integer := n;
    constant n : integer := 2;
    subtype word is std_logic_vector(n - 1 downto 0);
    signal w : word;
  begin
    blk_first <= first;
    blk_n <= n;
    blk_width <= w'length;
  end block;

  process
    use work.k.all;
    variable s : state := idle;
  begin
    wait for 1 ns;
    assert blk_first = 8 and blk_n = 2 and blk_width = 2 severity failure;
    assert negated(false) and not negated(true) severity failure;
    assert nested(5) = 5 + 1 + 2 + 3 + 2 + 3 + 3 + 24 + 1000 + 5 severity failure;
    assert widths = 1818 severity failure;
    -- The local declarations hide what the use clause makes visible
    assert n = 8 and work.k.n = 40 and later = 51 severity failure;
    s := run;
    assert s = work.k.run and state'pos(s) = 1 severity failure;
    -- Aliases of parts of a constant and of a signal
    assert high = "1010" and work.k.high(3) = '1' and work.k.high(2 downto 1) = "01"
      severity failure;
    work.k.low <= "0110";
    wait for 1 ns;
    assert work.k.s = x"56" and low(2) = '1' and work.k.low = "0110" severity failure;
    report "done";
    std.env.finish;
  end process;
end architecture;
