-- DESCRIPTION: Verilator: VHDL calls whose value nobody needs, and what their place says about them
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
entity t is
end entity;
architecture test of t is
  type matrix is array (integer range <>) of std_logic_vector;
  type cube is array (integer range <>) of matrix;
  constant value : cube(11 downto 10)(20 downto 19)(30 to 31) := (("00", "01"), ("10", "11"));
  subtype outer_open is cube(open)(3 to 4)(6 downto 5);
  subtype inner_open is cube(1 to 2)(3 to 4);

  function lefts(x : outer_open := value) return integer is
  begin
    return 10000 * x'left + 100 * x(x'left)'left + x(x'left)(x(x'left)'left)'left;
  end function;
  function lefts2(x : inner_open := value) return integer is
  begin
    return 10000 * x'left + 100 * x(x'left)'left + x(x'left)(x(x'left)'left)'left;
  end function;

  -- Not an operator that a condition can use
  function "and"(l, r : boolean) return integer is
  begin
    return 17;
  end function;

  -- Pure, but has to run for what it prints
  function noisy(k : integer) return integer is
  begin
    report "NOISY " & integer'image(k);
    return k;
  end function;
  function noisy_bits(k : integer) return std_logic_vector is
  begin
    report "NOISY " & integer'image(k);
    return "0011";
  end function;
begin
  process
    variable count : integer := 0;
    variable three : integer := 3;
    variable no : boolean := false;
    variable null_bits : std_logic_vector(0 downto 1);
    variable v : std_logic_vector(7 downto 0) := x"5a";
    variable i : integer := 0;
    impure function f return std_logic_vector is
    begin
      count := count + 1;
      return null_bits;
    end function;
    impure function f return bit_vector is
    begin
      count := count + 100;
      return "";
    end function;
    impure function f return integer is
    begin
      count := count + 10;
      return 2;
    end function;
    impure function f return boolean is
    begin
      count := count + 1000;
      return true;
    end function;
  begin
    -- The place chooses the function
    null_bits := f;
    assert count = 1 severity failure;
    assert v(f downto 1)(1) = '1' severity failure;
    assert count = 11 severity failure;
    -- These calls do not run
    for k in 1 to 3 loop
      exit when false and f;
      next when true or f;
    end loop;
    if no and f then
      count := 0;
    end if;
    assert count = 11 severity failure;
    -- The bounds that the type of the formal leaves open come from the actual
    assert lefts(value) = 110306 and lefts = 110306 severity failure;
    assert lefts2(value) = 10330 and lefts2 = 10330 severity failure;
    -- Each of these prints, 14 times in total
    assert not is_x(noisy_bits(3)) severity failure;  -- 1
    v(1 downto 0) := v(noisy(3) + 1 downto noisy(3));  -- 2
    v(1 downto 0) := v(noisy(three) + 1 downto noisy(three));  -- 2
    null_bits(noisy(three) downto 4) := "";  -- 1
    for k in noisy(1) to noisy(2) loop  -- 2
      i := i + 1;
    end loop;
    for k in noisy(three) to noisy(three) + 1 loop  -- 2
      i := i + 1;
    end loop;
    assert i = 4 severity failure;
    case? noisy_bits(three) is  -- 1
      when "0--1" => null;
      when "1---" => i := 0;
      when others => i := 1;
    end case?;
    for k in 1 to 3 loop
      exit when noisy(3) = k + 1;  -- 2
    end loop;
    if noisy(3) = 3 then  -- 1
      i := 5;
    end if;
    assert i = 5 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
