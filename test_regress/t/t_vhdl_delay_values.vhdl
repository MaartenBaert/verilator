-- DESCRIPTION: Verilator: VHDL delayed values of calls, real elements and aliases
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Delayed values that come from an impure function, go to real and physical elements, or to an
-- alias of a part of a signal

library ieee;
use ieee.std_logic_1164.all;

entity t is end entity;

architecture sim of t is
  type reals_t is array (0 to 2) of real;
  type rec_t is record
    x : real;
    t : time;
  end record;
  signal r : reals_t := (1.0, 2.0, 3.0);
  signal q : rec_t := (0.5, 1 ns);
  signal i, j : integer := 0;
  signal s : std_logic_vector(3 downto 0) := "0000";
  signal clk : bit := '0';
  alias high : std_logic_vector(1 downto 0) is s(3 downto 2);
  alias lowest : std_logic is s(0);
  signal changes : integer := 0;
begin
  clk <= not clk after 5 ns when now < 40 ns;

  process
    variable n : integer := 0;
    impure function next_n return integer is
    begin
      n := n + 1;
      return n;
    end function;
  begin
    r(1) <= 4.5 after 1 ns, r(0) + r(2) after 2 ns;
    q.x <= 2.5 after 1 ns;
    q.t <= q.t * 3 after 2 ns;
    i <= next_n after 1 ns;
    j <= next_n after 3 ns;
    high <= "11" after 1 ns;
    lowest <= '1' after 2 ns;
    wait for 1 ns;
    assert r = (1.0, 4.5, 3.0) and q.x = 2.5 and q.t = 1 ns severity failure;
    assert i = 1 and n = 2 and s = "1100" severity failure;
    wait on lowest for 5 ns;
    assert now = 2 ns and r(1) = 4.0 and q.t = 3 ns and s = "1101" severity failure;
    r <= (others => 9.0) after 1 ns;
    r(2) <= 7.0 after 2 ns;
    wait until high = "11" and r(2) = 7.0 for 10 ns;
    assert now = 4 ns and r = (9.0, 9.0, 7.0) and j = 2 severity failure;
    for k in 1 to 5 loop
      next when k = 2;
      s(k mod 4) <= '0' after k * 1 ns;
      exit when k = 4;
      wait on clk for 3 ns;
    end loop;
    assert now = 8 ns and s = "0101" and changes = 1 severity failure;
    wait for 4 ns;
    assert s = "0100" and changes = 2 severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;

  process (high)
  begin
    if now > 0 ns then
      changes <= changes + 1;
    end if;
  end process;
end architecture;
