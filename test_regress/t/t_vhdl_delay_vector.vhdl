-- DESCRIPTION: Verilator: VHDL delays of the elements of arrays and records
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The drivers of a composite signal are those of its scalar elements, so each element keeps or
-- drops its pending transactions on its own (IEEE 1076-2008 10.5.2.2)

entity t is end entity;

architecture sim of t is
  type ints_t is array (0 to 2) of integer range 0 to 255;
  type rec_t is record
    v : ints_t;
    e : boolean;
  end record;
  signal x : bit_vector(3 downto 0) := "0000";
  signal y, conc, sl, part : bit_vector(3 downto 0) := "0000";
  signal r : rec_t := ((1, 2, 3), false);
  signal n : integer range 0 to 7 := 0;
begin
  conc <= x after 5 ns;
  conc_part : part(3 downto 2) <= x(1 downto 0) after 2 ns;

  p : process (x)
  begin
    y <= x after 5 ns;
    part(0) <= x(0) after 3 ns;
    part(1) <= x(0) after 1 ns, not x(0) after 2 ns;
  end process;

  stimulus : process
  begin
    wait for 10 ns;
    x <= "0001";
    wait for 1 ns;
    x <= "0011";  -- Bit 0 has the same value, so it still changes at 15 ns
    wait for 4 ns;  -- 15 ns
    assert y = "0001" and conc = "0001" severity failure;
    assert part = "1101" severity failure;
    wait for 1 ns;
    assert y = "0011" and conc = "0011" severity failure;
    x <= "0000";
    wait for 2 ns;  -- 18 ns
    x <= "0110";  -- Bit 1 never falls
    wait for 3 ns;  -- 21 ns
    assert y = "0010" and conc = "0010" severity failure;
    wait for 2 ns;  -- 23 ns
    assert y = "0110" and conc = "0110" severity failure;
    wait;
  end process;

  elements : process
    variable i : integer := 1;
  begin
    r.v <= (10, 20, 30) after 4 ns;
    r.e <= true after 6 ns;
    wait for 1 ns;
    r.v(i) <= 21 after 4 ns;  -- An integer is one scalar whatever bits it shares
    r.v(2) <= 30 after 4 ns;
    n <= 3 after 2 ns;
    wait for 1 ns;
    r.v(0) <= 11;  -- Drops the pending 10
    n <= 1 after 3 ns;  -- Drops the 3, though both are odd
    wait for 0 ns;
    assert r.v = (11, 2, 3) severity failure;
    wait for 2 ns;  -- 4 ns
    assert r.v = (11, 2, 30) and not r.e and n = 0 severity failure;
    wait for 1 ns;  -- 5 ns
    assert r.v = (11, 21, 30) and n = 1 severity failure;
    wait for 1 ns;
    assert r.e severity failure;
    wait;
  end process;

  -- The bounds of the slice are only known at run time
  slices : process
    variable i : integer := 0;
  begin
    sl(i + 1 downto i) <= "11" after 1 ns;
    wait for 0 ns;
    i := 2;
    sl(i + 1 downto i) <= "10" after 2 ns;
    wait for 1 ns;
    assert sl = "0011" severity failure;
    sl(i) <= '1' after 2 ns;
    wait for 1 ns;
    assert sl = "1011" severity failure;
    wait for 1 ns;
    assert sl = "1111" severity failure;
    sl <= (others => '0') after 1 ns, "1001" after 3 ns;
    wait for 1 ns;
    assert sl = "0000" severity failure;
    wait for 2 ns;
    assert sl = "1001" severity failure;
    wait for 30 ns;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
