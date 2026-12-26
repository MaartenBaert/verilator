-- DESCRIPTION: Verilator: operators called by their string and expanded names
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package p is
  type c is record r : integer; end record;
  function "+" (a, b : c) return c;
  function "-" (a : c) return c;
  function "and" (a, b : integer) return integer;
  function "+" (a, b : unsigned) return unsigned;
end package;

package body p is
  function "+" (a, b : c) return c is
  begin
    return (r => a.r + b.r);
  end function;
  function "-" (a : c) return c is
  begin
    return (r => -a.r);
  end function;
  function "and" (a, b : integer) return integer is
  begin
    return a * b;
  end function;
  function "+" (a, b : unsigned) return unsigned is
  begin
    return to_unsigned(99, a'length);
  end function;
end package body;

entity t is
end entity;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

architecture a of t is
  constant one : work.p.c := (r => 1);
  constant two : work.p.c := (r => 2);
  signal u : unsigned(7 downto 0) := x"05";
  signal i : integer := 7;
  signal v : std_logic_vector(7 downto 0) := x"0f";
begin
  process
    variable w : unsigned(7 downto 0);
    variable x : work.p.c;
    variable b : boolean;
    variable s : std_logic;
  begin
    wait for 1 ns;
    w := ieee.numeric_std."+"(u, 1);
    assert w = 6 report "expanded +" severity failure;
    assert "+"(i, 1) = 8 report "string +" severity failure;
    assert "-"(i) = -7 report "unary -" severity failure;
    assert "-"(i, 2) = 5 report "binary -" severity failure;
    b := ieee.numeric_std."="(u, u);
    assert b report "expanded =" severity failure;
    s := "and"(v);
    assert s = '0' report "reduction and" severity failure;
    s := "or"(v);
    assert s = '1' report "reduction or" severity failure;
    assert "not"(v) = x"f0" report "not" severity failure;
    assert "AND"(v, x"03") = x"03" report "upper case and" severity failure;
    x := work.p."+"(one, two);
    assert x.r = 3 report "user expanded" severity failure;
    report "All Finished";
    std.env.finish;
  end process;

  process
    use work.p.all;
    variable x, y : c;
    variable w : unsigned(7 downto 0);
  begin
    x := "+"((r => 1), (r => 2));
    assert x.r = 3 report "user string +" severity failure;
    y := "-"(x);
    assert y.r = -3 report "user unary -" severity failure;
    assert "and"(6, 7) = 42 report "user and" severity failure;
    -- The user's "+" hides nothing when the library's is named in full
    w := ieee.numeric_std."+"(u, u);
    assert w = 10 report "predefined despite user +" severity failure;
    w := work.p."+"(u, u);
    assert w = 99 report "user unsigned +" severity failure;
    wait;
  end process;
end architecture;
