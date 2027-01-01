-- DESCRIPTION: Verilator: run-time checks of VHDL in Verilog
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity leaf is
  generic (N : positive := 6);
  port (clk : in std_logic; i : in unsigned(3 downto 0); s : in signed(7 downto 0);
      q : out std_logic; c : out std_logic; r : out signed(3 downto 0));
end;
architecture a of leaf is
  signal v : std_logic_vector(N - 1 downto 0) := (others => '1');
begin
  process (clk) begin
    if rising_edge(clk) then
      q <= v(to_integer(i));
    end if;
  end process;
  c <= v(to_integer(i));
  r <= resize(s, 4);
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity mid is
  port (clk : in std_logic; i : in unsigned(3 downto 0); s : in signed(7 downto 0);
      q : out std_logic_vector(1 downto 0); c : out std_logic_vector(1 downto 0);
      r : out signed(3 downto 0));
end;
architecture a of mid is
begin
  g : for k in 0 to 1 generate
    u : entity work.leaf generic map (N => 6 + 4 * k) port map (clk, i, s, q(k), c(k), open);
  end generate;
  r <= resize(s, 4);
end;
