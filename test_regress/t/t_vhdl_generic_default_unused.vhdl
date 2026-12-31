-- DESCRIPTION: Verilator: VHDL default of a generic that no instance uses and that does not fit
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

package p is
  procedure pack(a : in std_logic_vector; signal q : out std_logic_vector(11 downto 0));
end package;

package body p is
  procedure pack(a : in std_logic_vector; signal q : out std_logic_vector(11 downto 0)) is
  begin
    for i in 0 to 3 loop
      q(i * 3 + 2 downto i * 3) <= a(i * 3 + 2 downto i * 3);
    end loop;
  end procedure;
end package body;

library ieee;
use ieee.std_logic_1164.all;

entity sub is
  generic (g : positive := 5);  -- Too small for the slices of pack
  port (a : in std_logic_vector(g - 1 downto 0); q : out std_logic_vector(g - 1 downto 0));
end entity;

architecture inv of sub is
  signal n : std_logic_vector(g - 1 downto 0);
begin
  n <= not a;
  work.p.pack(n, q);
end architecture;

architecture rtl of sub is
begin
  work.p.pack(a, q);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity good is
  generic (g : positive := 3);
  port (q : out std_logic_vector(g - 1 downto 0));
end entity;

architecture rtl of good is
begin
  q <= (others => '1');
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity rec is  -- The default is too small for the slice, and only a dead generate uses it
  generic (g : positive := 2);
  port (q : out std_logic_vector(2 downto 0));
end entity;

architecture rtl of rec is
begin
  more : if g > 3 generate
    u : entity work.rec generic map (g => g - 1) port map (q => q);
  end generate;
  last : if g <= 3 generate
    signal x : std_logic_vector(g - 1 downto 0) := (others => '1');
  begin
    q <= x(2 downto 0);
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture sim of t is
  component sub is
    generic (g : positive := 5);
    port (a : in std_logic_vector(g - 1 downto 0); q : out std_logic_vector(g - 1 downto 0));
  end component;
  signal a : std_logic_vector(11 downto 0) := x"5A3";
  signal q1, q2, q3 : std_logic_vector(11 downto 0);
  signal g1, r1, r2 : std_logic_vector(2 downto 0);
begin
  u1 : component sub generic map (g => 12) port map (a => a, q => q1);
  u2 : entity work.sub(rtl) generic map (g => 12) port map (a => a, q => q2);
  u3 : entity work.sub(inv) generic map (g => 12) port map (a => a, q => q3);
  u4 : entity work.good generic map (g => open) port map (q => g1);
  dead : if a'length = 5 generate
    u5 : entity work.sub(rtl) generic map (g => 5) port map (a => a, q => q1);
    u6 : entity work.rec port map (q => r2);
  end generate;
  u7 : entity work.rec generic map (g => 5) port map (q => r1);

  process
  begin
    wait for 1 ns;
    assert q1 = x"5A3" and q2 = x"5A3" and q3 = x"A5C" severity failure;
    assert g1 = "111" and r1 = "111" severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
