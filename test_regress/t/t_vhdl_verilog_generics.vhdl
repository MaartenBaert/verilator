-- DESCRIPTION: Verilator: Verilog sets generics of VHDL entities
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity counter is
  generic (
    WIDTH : positive := 4;
    step : integer := 1
  );
  port (
    clk : in std_logic;
    q : out std_logic_vector(WIDTH - 1 downto 0)
  );
end entity counter;

architecture rtl of counter is
  signal count : unsigned(WIDTH - 1 downto 0) := (others => '0');
begin
  process (clk)
  begin
    if rising_edge(clk) then
      count <= unsigned(signed(count) + step);
    end if;
  end process;
  q <= std_logic_vector(count);
end architecture rtl;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity kinds is
  generic (
    i : integer := -3;
    b : boolean := false;
    l : std_logic := '0';
    n : positive := 8;
    v : std_logic_vector(n - 1 downto 0) := (others => '0');
    s : signed(7 downto 0) := (others => '1');
    t : string := "none";
    r : real := 0.5
  );
  port (
    oi : out std_logic_vector(31 downto 0);
    ob, ol : out std_logic;
    ov : out std_logic_vector(15 downto 0);
    os : out std_logic_vector(7 downto 0);
    length, char : out std_logic_vector(7 downto 0);
    ore : out std_logic_vector(31 downto 0)
  );
end entity kinds;

architecture rtl of kinds is
begin
  oi <= std_logic_vector(to_signed(i, 32));
  ob <= '1' when b else '0';
  ol <= l;
  ov <= std_logic_vector(resize(unsigned(v), 16));
  os <= std_logic_vector(s);
  length <= std_logic_vector(to_unsigned(t'length, 8));
  char <= std_logic_vector(to_unsigned(character'pos(t(t'high)), 8));
  ore <= std_logic_vector(to_signed(integer(r * 100.0), 32));
end architecture rtl;

-- Each level is in the other language, down to n = 0
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity level is
  generic (n : natural);
  port (
    a : in std_logic_vector(7 downto 0);
    y : out std_logic_vector(7 downto 0)
  );
end entity level;

architecture rtl of level is
  component level_v is
    generic (n : natural);
    port (
      a : in std_logic_vector(7 downto 0);
      y : out std_logic_vector(7 downto 0)
    );
  end component;
  signal below : std_logic_vector(7 downto 0);
begin
  last : if n = 0 generate
    y <= a;
  end generate;
  more : if n > 0 generate
    u : level_v generic map (n => n - 1) port map (a => a, y => below);
    y <= std_logic_vector(resize(unsigned(below) * 3, 8));
  end generate;
end architecture rtl;
