-- DESCRIPTION: Verilator: legal forms that were refused
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.std_logic_arith.all;

entity sub is
  port (i : in std_logic; o : out std_logic);
end entity;

architecture a of sub is
begin
  o <= i;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.std_logic_arith.all;

entity t is
end entity;

architecture a of t is
  signal one : std_logic := '1';
  signal q0, q1 : std_logic;
  signal held : integer := 3;
  signal bus8 : std_ulogic_vector(7 downto 0) := x"5a";
begin
  -- Keeps its value
  held <= held;

  -- Two blocks, one instance label
  b0 : block is
  begin
    u : entity work.sub port map (one, q0);
  end block;
  b1 : block is
  begin
    u : entity work.sub port map (q0, q1);
  end block;

  process
    procedure hold_low(signal s : in std_ulogic_vector) is
    begin
      s <= force (s'range => '0');
      wait for 1 ns;
      assert s = x"00" severity failure;
      s <= release;
      wait for 1 ns;
    end procedure;
    variable n : integer := 0;
    variable x, y : unsigned(7 downto 0);
  begin
    wait for 1 ns;
    assert q1 = '1' and held = 3 severity failure;
    hold_low(bus8);
    assert bus8 = x"5a" severity failure;
    -- The division is never reached with a zero divisor
    for j in -2 to 2 loop
      next when j = 0;
      n := n + 8 / j;
    end loop;
    assert n = 0 severity failure;
    for j in 0 to 3 loop
      exit when j = 2;
      n := n + 8 / (j - 2);
    end loop;
    assert n = -12 severity failure;
    -- An exit after a next that is taken does not happen
    n := 0;
    for j in 0 to 3 loop
      n := n + 1;
      next when one = '1';
      exit when j = 2;
    end loop;
    assert n = 4 severity failure;
    -- std_logic_arith's sum is also a std_logic_vector
    x := conv_unsigned(5, 8);
    y := conv_unsigned(1, 8);
    assert x + y = std_logic_vector'(x"06") severity failure;
    wait;
  end process;
end architecture;
