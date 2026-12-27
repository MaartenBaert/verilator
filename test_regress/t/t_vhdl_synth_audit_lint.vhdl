-- DESCRIPTION: Verilator: VHDL that is neither a function nor a register
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (
    clk, en : in std_logic;
    a, b : in unsigned(3 downto 0);
    kept, shared_q, delayed, two, late, stable, both, chain, forced : out unsigned(3 downto 0);
    resolved : out std_logic);
end;

architecture rtl of t is
  shared variable sv : unsigned(3 downto 0);
  signal loop1, loop2 : unsigned(3 downto 0);
  signal bits : unsigned(4 downto 0);
begin
  process (a)  -- Keeps v
    variable v : unsigned(3 downto 0);
  begin
    kept <= v;
    v := a;
  end process;

  process (clk) begin
    if rising_edge(clk) then
      sv := a;
    end if;
  end process;
  process (clk) begin
    if rising_edge(clk) then
      shared_q <= sv;
    end if;
  end process;

  delayed <= a after 2 ns;

  process begin  -- Two states in one process
    wait until rising_edge(clk);
    two <= a;
    wait until rising_edge(clk);
    two <= b;
  end process;

  process begin
    late <= a;
    wait for 5 ns;
  end process;

  process (a, b) begin
    if b'stable then
      stable <= a;
    else
      stable <= b;
    end if;
  end process;

  process (clk, a) begin
    if clk'event then
      both <= a;
    end if;
  end process;

  loop1 <= loop2 and a;
  loop2 <= loop1 or b;

  -- No loop, since each bit depends on the one below only
  bits(0) <= en;
  gen : for i in 0 to 3 generate
    bits(i + 1) <= bits(i) xor a(i);
  end generate;
  chain <= bits(4 downto 1);

  resolved <= a(0) when en = '1' else 'Z';
  resolved <= b(0) when en = '0' else 'Z';

  process (a) begin  -- No logic, but the audit cannot tell
    forced <= force a;
  end process;

  process (a, en) begin  -- A message is no logic
    assert en = '0' or a /= 9 report "nine" severity note;
  end process;
end;
