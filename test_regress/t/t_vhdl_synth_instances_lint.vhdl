-- DESCRIPTION: Verilator: VHDL test
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

-- Four registers in each instance
entity sub is
  port (clk, r1, r2 : in std_logic;
        d : in std_logic_vector(3 downto 0);
        q : out std_logic_vector(3 downto 0));
end entity;

architecture rtl of sub is
  signal rst : std_logic := '0';
  signal inv : std_logic := '1';
begin
  inv <= not r1;
  rst <= inv or r2;
  g : for i in 0 to 3 generate
    process (clk, rst) begin
      if rst = '1' then
        q(i) <= '0';
      elsif rising_edge(clk) then
        q(i) <= d(i);
      end if;
    end process;
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity once is
  port (clk, r1, r2 : in std_logic;
        d : in std_logic_vector(3 downto 0);
        q : out std_logic_vector(3 downto 0));
end entity;

architecture rtl of once is
  signal ck : std_logic := '0';
begin
  -- A clock that never changes has four registers too
  g : for i in 0 to 3 generate
    process (ck) begin
      if rising_edge(ck) then
        q(i) <= d(i) xor r1 xor r2 xor clk;
      end if;
    end process;
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (clk, r1, r2 : in std_logic;
        d : in std_logic_vector(3 downto 0);
        q1, q2, q3, q4 : out std_logic_vector(3 downto 0));
end entity;

architecture rtl of t is
begin
  u1 : entity work.sub port map (clk, r1, r2, d, q1);
  u2 : entity work.sub port map (clk, r1, r2, d, q2);
  u3 : entity work.sub port map (clk, r2, r1, d, q3);
  u4 : entity work.once port map (clk, r1, r2, d, q4);
end architecture;
