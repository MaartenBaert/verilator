-- DESCRIPTION: Verilator: names that only other scopes and architectures have
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

entity leaf is
  port (d : in std_logic; q : out std_logic);
end entity;

architecture extended of leaf is
  signal \HIDDEN\ : std_logic;
begin
  \HIDDEN\ <= not d;
  q <= \HIDDEN\;
end architecture;

architecture unused of leaf is
  signal \HIDDEN\, HIDDEN, \D\ : std_logic;
begin
  hidden <= '0';
  \HIDDEN\ <= '1';
  \D\ <= '1';
  q <= '0';
end architecture;

architecture regular of leaf is
  signal Hidden : std_logic;
begin
  hidden <= d;
  q <= hidden;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity value is
  generic (n : natural := 1);
  port (d : in std_logic; q : out std_logic);
end entity;

architecture rtl of value is
  signal state : std_logic_vector(n - 1 downto 0);
begin
  state <= (others => d);
  q <= state(0);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity both is
  port (d : in std_logic; q1, q2, q3, q4 : out std_logic);
end entity;

architecture rtl of both is
begin
  a : entity work.leaf(regular) port map (d, q1);
  b : entity work.leaf(extended) port map (d, q2);
  c : entity work.value generic map (n => 3) port map (d, q3);
  e : entity work.value port map (d, q4);
  f : entity work.tapped port map (d);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity watch is
  port (d, sum : in std_logic);
end entity;

architecture rtl of watch is
begin
  process (all) is
  begin
    if sum = '1' then
      assert d = '1' report "The bind connects something else" severity failure;
    end if;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity watch_tap is
  port (\HIDDEN\, q : in std_logic);
end entity;

architecture rtl of watch_tap is
begin
  process (all) is
  begin
    if q = '1' then
      assert \HIDDEN\ = '1' report "The bind connects something else" severity failure;
    end if;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity add is
  port (d, q : in std_logic_vector(3 downto 0); sum : out std_logic_vector(3 downto 0));
end entity;

architecture rtl of add is
begin
  sum <= std_logic_vector(unsigned(d) + unsigned(q));
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity tapped is
  port (d : in std_logic);
end entity;

architecture rtl of tapped is
  signal Tap, q, item : std_logic;
  constant limit : natural := 9;
  component other_language is
    port (value : in std_logic);
  end component;
begin
  tap <= d;
  item <= '0';
  outer : block
  begin
    below : entity work.leaf(regular) port map (item, open);  -- Another one than below
  end block;
  VECTOR : component other_language port map (d);
  below : entity work.leaf(regular) port map (d, q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity sink is
  port (name, \TOP.name\ : in std_logic; q : out std_logic);
end entity;

architecture rtl of sink is
begin
  q <= name and not \TOP.name\;
end architecture;
