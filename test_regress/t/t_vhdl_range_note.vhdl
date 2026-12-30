-- DESCRIPTION: Verilator: notes on index ranges that a netlist has otherwise
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- By the source of std_logic_1164, `a and b` has the range 1 to 8, but 7 downto 0 in a netlist.
-- That is worth a note where the code depends on it, and only there.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity sub is
  port (x : in std_logic_vector; y : out std_logic);
end entity;

architecture test of sub is
begin
  y <= x(1);  -- Noted: a port takes the range of its actual
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (a, b : in std_logic_vector(7 downto 0); y : out std_logic_vector(15 downto 0));
end entity;

architecture test of t is
  constant MASK : std_logic_vector := not std_logic_vector'(x"0f");
  constant SAME : std_logic_vector := x"0f" and x"3c";

  -- These only take elements by their place
  function ones(x : std_logic_vector) return natural is
    variable n : natural := 0;
  begin
    for i in x'range loop
      if x(i) = '1' then
        n := n + 1;
      end if;
    end loop;
    return n + x'length;
  end function;
  function flip(x : std_logic_vector) return std_logic_vector is
    variable r : std_logic_vector(x'range) := (x'range => '0');
  begin
    for i in r'range loop
      r(i) := not x(i);
    end loop;
    return r;
  end function;
  function first(x : std_logic_vector) return std_logic is
    alias z : std_logic_vector(x'length - 1 downto 0) is x;
  begin
    return x(x'left) xor z(0) xor z(z'high);
  end function;

  -- These depend on the range
  function bit_one(x : std_logic_vector) return std_logic is
  begin
    return x(1);
  end function;
  function top(x : std_logic_vector) return std_logic is
  begin
    return x(x'high);
  end function;
  function weights(x : std_logic_vector) return natural is
    variable n : natural := 0;
  begin
    for i in x'range loop
      if x(i) = '1' then
        n := n + i;
      end if;
    end loop;
    return n;
  end function;
  function copied(x : std_logic_vector) return std_logic is
    variable r : std_logic_vector(x'range) := x;
  begin
    return r(2);
  end function;
  function renamed(x : std_logic_vector) return std_logic is
    alias z is x;
  begin
    return z(3);
  end function;
  function inner(x : std_logic_vector) return std_logic is
  begin
    return x(4);
  end function;
  function outer(x : std_logic_vector) return std_logic is
  begin
    return inner(x);
  end function;
begin
  u_sub : entity work.sub port map (x => a and b, y => y(0));
  y(1) <= bit_one(a or b);
  y(2) <= top(a xor b);
  y(3) <= '1' when weights(a and b) > 5 else '0';
  y(4) <= copied(not a);
  y(5) <= renamed(not a);
  y(6) <= outer(a and b);
  y(7) <= first(a and b);
  y(8) <= flip(a and b)(5);  -- Noted: a part of the result itself
  y(9) <= '1' when ones(a and b) > 9 else '0';
  y(10) <= MASK(2) and SAME(SAME'left);
  y(11) <= bit_one(a);  -- The range of a signal is its own
  y(12) <= bit_one(std_logic_vector(unsigned(a) + 1));  -- 7 downto 0 by the source too
  y(15 downto 13) <= "000";
end architecture;
