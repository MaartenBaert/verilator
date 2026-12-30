-- DESCRIPTION: Verilator: VHDL delayed drivers that release a bus
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A bus that a memory and a test bench drive and release after a delay, whole and in parts. A pull
-- shows what is released.

library ieee;
use ieee.std_logic_1164.all;

entity memory is
  generic (
    ACCESS_TIME : time;
    HOLD_TIME : time
  );
  port (
    clk, we, oe : in std_logic;
    dq : inout std_logic_vector(3 downto 0) := "ZZZZ"
  );
end entity;

architecture sim of memory is
  signal data : std_logic_vector(3 downto 0) := "0000";
begin
  process (clk)
  begin
    if rising_edge(clk) then
      if we = '1' then
        data <= dq;
      end if;
      if oe = '1' then
        dq <= data after ACCESS_TIME;
      else
        dq <= (others => 'Z') after HOLD_TIME;
      end if;
    end if;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is end entity;

architecture sim of t is
  signal clk, we, oe, en : std_logic := '0';
  signal dq : std_logic_vector(3 downto 0) := "ZZZZ";
  signal line_o, half_o : std_logic := 'Z';
begin
  dut : entity work.memory
    generic map (ACCESS_TIME => 3 ns, HOLD_TIME => 1 ns)
    port map (clk, we, oe, dq);

  clk <= not clk after 5 ns when now < 100 ns;  -- Rises at 5, 15, 25, ...
  line_o <= '0' after 2 ns when en = '1' else 'Z' after 1 ns;
  half_o <= 'Z', '1' after 4 ns, 'Z' after 8 ns;
  dq <= "HHHH";
  line_o <= 'H';
  half_o <= 'L';

  bench : process
  begin
    dq <= "1010";
    we <= '1';
    wait until rising_edge(clk);  -- 5 ns
    dq <= "ZZZZ" after 2 ns;
    we <= '0' after 2 ns;
    wait for 1 ns;
    assert to_x01(dq) = "1010" severity failure;
    assert to_x01(half_o) = '1' severity failure;
    wait for 1 ns;
    assert to_x01(dq) = "1111" severity failure;
    oe <= '1';
    wait for 2 ns;
    assert to_x01(half_o) = '0' severity failure;
    wait until rising_edge(clk);  -- 15 ns
    wait for 2999 ps;
    assert to_x01(dq) = "1111" severity failure;
    wait for 1 ps;
    assert to_x01(dq) = "1010" severity failure;
    oe <= '0';
    en <= '1';
    wait for 1 ns;
    assert to_x01(line_o) = '1' severity failure;
    wait for 1 ns;
    assert to_x01(line_o) = '0' severity failure;
    en <= '0';
    wait until rising_edge(clk);  -- 25 ns
    assert to_x01(dq) = "1010" and to_x01(line_o) = '1' severity failure;
    wait for 1 ns;
    assert to_x01(dq) = "1111" severity failure;
    -- One element released apart from the others
    dq(3 downto 1) <= "011";
    dq(0) <= '0' after 1 ns, 'Z' after 2 ns;
    wait for 1 ns;
    assert to_x01(dq) = "0110" severity failure;
    wait for 1 ns;
    assert to_x01(dq) = "0111" severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
