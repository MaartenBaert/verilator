-- DESCRIPTION: Verilator: VHDL index range of a function result that depends on a return statement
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
  port (a : in std_logic_vector(7 downto 0); s : in std_logic;
        y, z : out integer; w : out std_logic_vector(3 downto 0));
end entity;

architecture a of t is
  function part(v : std_logic_vector(7 downto 0); low : std_logic) return std_logic_vector is
  begin
    if low = '1' then
      return v(4 downto 1);
    end if;
    return v(7 downto 4);
  end function;
  function same(v : std_logic_vector(7 downto 0); low : std_logic) return std_logic_vector is
    variable r : std_logic_vector(7 downto 4) := v(3 downto 0);
  begin
    if low = '1' then
      return v(7 downto 4);
    end if;
    return r;
  end function;
  function left_of(v : std_logic_vector) return integer is
  begin
    return v'left;  -- Warns
  end function;
  function ones(v : std_logic_vector) return integer is
    variable n : integer := 0;
  begin
    for i in v'range loop
      if v(i) = '1' then
        n := n + 1;
      end if;
    end loop;
    return n;
  end function;
begin
  y <= left_of(part(a, s));
  z <= ones(part(a, s)) + left_of(same(a, s));
  w <= part(a, s);
end architecture;
