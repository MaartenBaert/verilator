-- DESCRIPTION: Verilator: a conditional assignment of an array in a recursive call
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity t;

architecture rtl of t is
  type arr_t is array (0 to 3) of std_logic_vector(1 downto 0);
  function f (a : std_logic_vector(1 downto 0); n : natural := 1) return std_logic_vector is
    variable v : arr_t := (others => "00");
  begin
    if n = 1 then
      return f(a, 0);
    end if;
    if a(0) = '1' then
      v := (others => "11");
    else
      v(a'length + 1) := "01";
    end if;
    return v(0) & v(3);
  end function f;
  signal sel : std_logic_vector(1 downto 0) := "00";
  signal o : std_logic_vector(3 downto 0);
begin
  o <= f(sel);
  process
  begin
    wait for 1 ns;
    assert o = "0001" severity failure;
    sel <= "01";
    wait for 1 ns;
    assert o = "1111" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture rtl;
