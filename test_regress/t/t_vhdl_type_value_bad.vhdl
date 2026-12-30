-- DESCRIPTION: Verilator: VHDL values of another type than the construct needs
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Each marked value has another base type than its place needs (IEEE 1076-2008 12.5). GHDL
-- and nvc refuse every one of them.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity child is
  generic (R : real := 1.0);
end entity;

architecture rtl of child is
begin
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (i : in integer; b : in boolean; v : in std_logic_vector(7 downto 0));
end entity;

architecture rtl of t is
  type e_t is (e0, e1);
  type f_t is (f0, f1);
  type my_int_t is range 0 to 9;
  type my_real_t is range 0.0 to 9.0;
  type resistance_t is range 0 to 1000 units
    ohm;
  end units;
  type rec_t is record
    n : integer;
    b : boolean;
  end record;
  type ints_t is array (0 to 1) of integer;
  subtype nibble_t is std_logic_vector(3 downto 0);
  signal e : e_t;
  signal m, m2, m3 : my_int_t;
  signal x, x2 : my_real_t;
  signal r, r2 : real := 0.0;
  signal rec : rec_t;
  signal ints, ints2 : ints_t;
  signal n0, n1, n2, n3, n4, n5, n6, n7, n8 : integer;
  signal slv : std_logic_vector(7 downto 0);
  signal sl, sl2 : std_logic;
  constant c_real : real := 1;
  constant c_image : string := integer'image(true);
  type range_t is array (0 to 3.0) of integer;
  signal twice : nibble_t(1 downto 0);
  signal real_range : real range v'range;
  alias a_type : boolean is i;
  alias a_len : std_logic_vector(8 downto 0) is v;

  function early(n : integer) return integer is
  begin
    if n > 5 then
      return true;
    end if;
    return n;
  end function;
  function choose(n : integer; s : std_logic) return integer is
    variable r : integer;
  begin
    case s is
      when true => r := 1;
      when others => r := 2;
    end case;
    return r;
  end function;
  function assigned(n : integer) return integer is
    variable r : integer;
  begin
    r := true;
    return r;
  end function;
  function half(n : real) return real is
  begin
    return n / 2.0;
  end function;
  signal n_unit : integer;
begin
  -- A type that is declared by a range is no subtype of integer or real
  m <= i;
  m2 <= m + i;
  m3 <= my_int_t'succ(i);
  x <= r;
  x2 <= x * r;
  r <= 1;
  r2 <= half(1);
  n0 <= 1.0;
  n1 <= early(1);
  n2 <= integer'(b);
  n4 <= choose(1, v(0));
  n5 <= assigned(1);
  n6 <= 1 ns;
  n_unit <= ns;
  n7 <= 2 ohm;
  n8 <= now;
  n3 <= e_t'pos(i);
  rec <= (n => 1, b => 2);
  ints <= (1, true);
  ints2 <= (others => '0');
  slv <= (others => b);
  sl <= v(1.0);
  g_range : for k in 0 to 1.0 generate
  end generate;
  with e select sl2 <= '0' when f0, '1' when others;
  u_child : entity work.child generic map (R => 1);

  process
  begin
    case i is
      when true => null;
      when others => null;
    end case;
    case e is
      when f1 => null;
      when others => null;
    end case;
    for k in 0 to 1.5 loop
      null;
    end loop;
    report i;
    assert b report v;
    report integer'image(b);
    wait for 5;
  end process;
end architecture;
