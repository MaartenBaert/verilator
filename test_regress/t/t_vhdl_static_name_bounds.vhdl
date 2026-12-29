-- DESCRIPTION: Verilator: VHDL signal actuals whose index is a bound of an object
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The bounds of a signal or variable do not depend on its value

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture a of t is
  type rec_t is record
    f : std_logic_vector(5 downto 2);
  end record;
  signal x, y : std_logic_vector(7 downto 0) := x"5a";
  signal r : rec_t := (f => "1001");

  procedure copy(signal i : in std_logic; signal o : out std_logic) is
  begin
    o <= i;
  end procedure;
  procedure copy(signal i : in std_logic_vector; signal o : out std_logic_vector) is
  begin
    o <= i;
  end procedure;
begin
  copy(x(x'left), y(y'right));
  copy(x(r.f'low), y(y'low + 1));
  copy(x(r.f'left downto r.f'right), y(y'high downto y'high - 3));
  y(3 downto 2) <= "11";

  process
  begin
    wait for 1 ns;
    assert y = "01101100" report to_string(y) severity failure;
    x <= x"a7";
    wait for 1 ns;
    assert y = "10011111" report to_string(y) severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
