-- DESCRIPTION: Verilator: Warnings of Verilator that follow from a rule of Verilog
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- Neither this nor the next entity has the name of the file
entity Counter is
  generic (
    WIDTH : natural := 4
  );
  port (
    clk : in  std_logic;
    q   : out std_logic_vector(WIDTH - 1 downto 0)
  );
  signal idle : std_logic;  -- Reported
end;

architecture rtl of Counter is
  signal count : unsigned(WIDTH - 1 downto 0) := (others => '0');
  signal mark  : std_logic := '0';  -- Verilog gives it a value

  function step(x : unsigned; up : boolean) return unsigned is
    variable wide : unsigned(x'length downto 0);  -- A call may not use all of it
  begin
    wide := resize(x, x'length + 1) + 1;
    if up then
      return wide(x'length - 1 downto 0);
    end if;
    return x;
  end;
begin
  process (clk)
    variable v     : unsigned(WIDTH - 1 downto 0);
    variable spare : integer;  -- Reported
  begin
    if rising_edge(clk) then
      v := step(count, true);
      count <= step(v, false);
    end if;
  end process;
  idle <= count(0);
  q <= std_logic_vector(count) when mark = '0' else (others => '0');
end;

package state is
  generic (N : positive);
  signal level : bit_vector(N - 1 downto 0);
end;

library ieee;
use ieee.std_logic_1164.all;

entity leaf is
  port (
    clk : in  std_logic;
    q   : out std_logic_vector(5 downto 0)
  );
end;

architecture rtl of leaf is
  package local is new work.state generic map (N => 2);  -- Its signal is reported
begin
  local.level(0) <= '1';
  u: entity work.counter generic map (WIDTH => 6) port map (clk => clk, q => q);
end;

-- Verilog instantiates it only in a generate branch that does not remain
entity absent is
  generic (
    INVERT : boolean := false
  );
  port (
    a : in  bit;
    b : out bit
  );
end;

architecture rtl of absent is
begin
  b <= not a when INVERT else a;
end;
