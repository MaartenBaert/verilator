-- DESCRIPTION: Verilator: VHDL test
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

entity keep is
  port (clk, d : in std_logic;
        alone, both : inout std_logic := 'Z');
end entity;

architecture rtl of keep is
begin
  process (clk) begin
    if rising_edge(clk) then
      alone <= alone;  -- Nothing else drives this one
      both <= both;
    end if;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- A signal that is assigned to itself takes over the value of another driver. Attila does not do
-- that between clock edges, or if the other driver is at the other side of a port.
entity t is
  port (clk, d, e : in std_logic;
        q, r, s, u, v : out std_logic);
end entity;

architecture rtl of t is
  signal q_i, r_i, s_i, u_i, v_i : std_logic := 'Z';
begin
  process (clk) begin
    if rising_edge(clk) then
      q_i <= d;
    else
      q_i <= q_i;
    end if;
  end process;
  process (clk) begin
    if rising_edge(clk) then
      r_i <= d;
    else
      r_i <= r_i;
    end if;
  end process;
  r_i <= d when e = '1' else 'Z';
  process (clk) begin
    v_i <= '0';
    if rising_edge(clk) then
      v_i <= d;
    else
      v_i <= v_i;  -- Takes the place of the '0'
    end if;
  end process;
  v_i <= d when e = '1' else 'Z';
  i : entity work.keep port map (clk, d, s_i, u_i);
  u_i <= d when e = '1' else 'Z';
  (q, r, s, u, v) <= std_logic_vector'(q_i & r_i & s_i & u_i & v_i);
end architecture;
