-- DESCRIPTION: Verilator: operations that would fail in code that does not run, and bounds of a value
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

architecture sim of t is
  type color is (red, green, blue, white);
  type table is array (0 to 3) of natural;
  type words is array (natural range <>) of std_logic_vector(3 downto 0);
  subtype window is words(6 downto 4);
  constant squares : table := (0, 1, 4, 9);

  -- Each of these fails for the value of `d` that its guard keeps out, which is known in each
  -- iteration once the loop is unrolled
  function sum_of(v : std_logic_vector(31 downto 0)) return integer is
    variable d, sum : integer := 0;
  begin
    for i in 0 to 5 loop
      d := i;
      if d /= 0 then sum := sum + 12 / d; end if;
      if d /= 0 then sum := sum + 7 mod d; end if;
      if d < 3 then sum := sum + color'pos(color'succ(color'val(d))); end if;
      if d < 4 then sum := sum + squares(d); end if;
      d := i - 2;
      if d >= 0 then sum := sum + 2 ** d; end if;
      if d >= 0 then sum := sum + to_integer(to_unsigned(d, 4)); end if;
      if d >= 0 then sum := sum + natural(d); end if;
      if d >= 0 and v(d) = '1' then sum := sum + 100; end if;
      if d >= 0 then sum := sum + to_integer(unsigned(v(d downto 0))); end if;
      d := i * 10;
      if d < 28 and unsigned(v(d + 4 downto d)) = 1 then sum := sum + 1000; end if;
    end loop;
    return sum;
  end function;

  constant b : words(3 downto 1) := (x"1", x"2", x"3");
  constant s : string(2 to 4) := "abc";
  constant in_paren : words := (b);
  constant qualified : words := words'(b);
  constant with_mark : words := window(b);
  constant text_paren : string := (s);
  constant text_qualified : string := string'(s);

  function last(v : words) return natural is
    constant copy : words := words'(v);
  begin
    return copy'right;
  end function;

  signal clk : std_logic := '0';
  signal v : std_logic_vector(31 downto 0) := x"00100405";
  signal total : integer := 0;
begin
  process (clk)
    variable d : integer;
    variable sum : integer;
  begin
    if rising_edge(clk) then
      sum := 0;
      for i in 0 to 3 loop
        d := i;
        if d /= 0 then sum := sum + 12 / d; end if;
        if d > 0 then sum := sum + color'pos(color'pred(color'val(d))); end if;
        if d < 3 then sum := sum + squares(d + 1); end if;
      end loop;
      total <= sum;
    end if;
  end process;

  process
  begin
    assert sum_of(v) = 2293 report integer'image(sum_of(v)) severity failure;
    clk <= '1';
    wait for 1 ns;
    assert total = 22 + 3 + 14 report integer'image(total) severity failure;
    assert in_paren'left = 3 and in_paren'right = 1 and in_paren(3) = x"1" severity failure;
    assert qualified'left = 3 and qualified(1) = x"3" severity failure;
    assert with_mark'left = 6 and with_mark(4) = x"3" severity failure;
    assert text_paren'left = 2 and text_paren(4) = 'c' severity failure;
    assert text_qualified'right = 4 and text_qualified(2) = 'a' severity failure;
    assert last(b) = 1 and last((b)) = 1 and last(with_mark) = 4 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
