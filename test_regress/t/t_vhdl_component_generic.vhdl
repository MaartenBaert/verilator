-- DESCRIPTION: Verilator: VHDL component defaults of several types, and open port ranges
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The defaults of the component, from its package, replace those of the entity

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
package q is
  type byte_v is array (natural range <>) of std_logic_vector(7 downto 0);
  type cfg is record w : natural; n : integer; end record;
  constant dflt : cfg := (4, 9);
  type ctl is (off, slow, fast);
  component leaf is generic (c : cfg := dflt; m : ctl := fast; s : string := "ab";
  v : std_logic_vector(3 downto 0) := x"5"; r : real := 2.5; b : boolean := true);
  port (d : in std_logic_vector(3 downto 0) := x"3"; o : out integer); end component;
end package;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.q.all;
entity leaf is generic (b : boolean := false; c : cfg := (1, 1); m : ctl := off; s : string := "x";
v : std_logic_vector(3 downto 0) := x"0"; r : real := 0.5); port (o : out integer;
d : in std_logic_vector(3 downto 0)); end entity;
architecture a of leaf is begin
  o <= c.w + 10 * c.n + 100 * ctl'pos(m) + 1000 * s'length + 10000 * to_integer(unsigned(v)) + 100000 * integer(r * 2.0) + 1000000 * boolean'pos(b) + 10000000 * to_integer(unsigned(d));
end architecture;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.q.all;
entity cc is generic (n : natural := 3); port (a : in byte_v; clk : in std_logic; sel : in natural;
o : out byte_v(0 to n - 1); p : out std_logic_vector); end entity;
architecture a of cc is
  type st is (s0, s1);
  signal s : st := s0;
begin
  process (clk)
    variable i : natural;
  begin
    if rising_edge(clk) then
      case n is when 0 => null; when 1 to 3 => o(0) <= a(a'left);
      if n > 1 then o(n - 1) <= a(a'right); end if; when others => null; end case;
      case s is when s0 => s <= s1; when s1 => s <= s0; end case;
      case st'(s0) is when s0 => p <= (p'range => '1'); when s1 => null; end case;
    end if;
  end process;
end architecture;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.q.all;
entity t is end entity;
architecture a of t is
  signal o1, o2, o3 : integer; signal clk : std_logic := '0';
  signal x : std_logic_vector(7 downto 0) := x"c3"; signal y : byte_v(0 to 1);
  signal b2 : byte_v(5 downto 4) := (x"11", x"22"); signal o : byte_v(0 to 2);
  signal p : std_logic_vector(3 to 5); signal oo : byte_v(0 to 0);
  signal pp : std_logic_vector(1 downto 0);
begin
  u1 : leaf port map (o => o1);
  u2 : leaf generic map (m => slow, s => "abcd", c => (w => 2, n => 0)) port map (x"1", o2);
  u3 : entity work.leaf port map (o3, x"0");
  c1 : entity work.cc port map (b2, clk, 0, o, p);
  c2 : entity work.cc generic map (1) port map (a => y, clk => clk, sel => 0, o(0) => oo(0),
    p => pp);
  y <= (x, x);
  process begin
    clk <= '1'; wait for 1 ns;
    assert o1 = 30000000 + 1000000 + 500000 + 50000 + 2000 + 200 + 90 + 4
      report integer'image(o1) severity failure;
    assert o2 = 10000000 + 1000000 + 500000 + 50000 + 4000 + 100 + 2
      report integer'image(o2) severity failure;
    assert o3 = 0 + 100000 + 1000 + 11 report integer'image(o3) severity failure;
    assert o(0) = x"11" and o(2) = x"22" and p = "111" and oo(0) = x"c3"
      and pp = "11" severity failure;
    wait;
  end process;
end architecture;
