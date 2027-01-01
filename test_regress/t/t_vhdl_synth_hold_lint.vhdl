-- DESCRIPTION: Verilator: VHDL test
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

-- A signal that is assigned to itself keeps its value. What decides about that only matters if
-- another assignment comes before it.
entity t is
  port (clk, rst, en : in std_logic;
        x : in std_logic_vector(3 downto 0);
        q1, q2, q3, q4, q5, q6, q7 : out std_logic_vector(3 downto 0));
end entity;

architecture rtl of t is
begin
  -- None of these gives a message
  process (clk, rst) begin
    if rst = '1' then
      q1 <= x"0";
    elsif rising_edge(clk) then
      q1 <= x;
    else
      q1 <= q1;
    end if;
  end process;
  process (clk, rst) begin
    q2 <= q2;
    if rst = '1' then
      q2 <= x"0";
    elsif rising_edge(clk) then
      q2 <= x;
      if en = '1' then
        q2 <= q2;
      end if;
    end if;
  end process;
  process (clk, rst, x)
    variable v : std_logic_vector(3 downto 0);
  begin
    v := x;
    v := x"5";  -- This is what the reset gives
    if rst = '1' then
      q3 <= v;
    elsif rising_edge(clk) then
      q3 <= x;
    end if;
  end process;

  process (clk, x) begin  -- This needs en, and is a latch
    q4 <= x;
    if en = '1' then
      q4 <= q4;
    end if;
    if rising_edge(clk) then
      q5 <= x;
    end if;
  end process;
  process (x, en) begin  -- A latch without a clock
    q6 <= x;
    if en = '1' then
      q6 <= q6;
    end if;
  end process;
  process (clk, x) begin  -- An edge that stops logic for a moment
    q7 <= x;
    if rising_edge(clk) then
      q7 <= q7;
    end if;
  end process;
end architecture;
