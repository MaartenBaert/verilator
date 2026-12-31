-- DESCRIPTION: Verilator: a memory in a generate, whose initial value calls a function of the same part
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
package p is type slm is array (natural range <>, natural range <>) of std_logic; function f(s : string; n, w : natural) return slm; end;
package body p is function f(s : string; n, w : natural) return slm is variable r : slm(n - 1 downto 0, w - 1 downto 0) := (others => (others => '0')); begin return r; end; end;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.p.all;
entity e is generic (depth : positive := 8; name : string := ""); port (clk : in std_logic; a : in unsigned(2 downto 0); q : out std_logic_vector(3 downto 0)); end;
architecture x of e is begin
  g : if depth > 3 generate
    subtype word_t is std_logic_vector(3 downto 0);
    type ram_t is array (0 to depth - 1) of word_t;
    impure function init(name : string) return ram_t is variable m : slm(depth - 1 downto 0, word_t'range); variable r : ram_t; begin
      if name'length = 0 then return (others => (others => '0')); else m := f(name, depth, 4); end if;
      for i in m'range(1) loop for j in word_t'range loop r(i)(j) := m(i, j); end loop; end loop;
      return r;
    end;
    signal ram : ram_t := init(name);
  begin
    process (clk) begin if rising_edge(clk) then q <= ram(to_integer(a)); ram(to_integer(a)) <= std_logic_vector(a) & '1'; end if; end process;
  end generate;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity t;

architecture sim of t is
  signal clk : std_logic := '0';
  signal a : unsigned(2 downto 0) := "011";
  signal q, r : std_logic_vector(3 downto 0);
begin
  u : entity work.e port map (clk => clk, a => a, q => q);
  v : entity work.e generic map (depth => 8, name => "x") port map (clk => clk, a => a, q => r);
  check : process
  begin
    wait for 1 ns;
    clk <= '1';
    wait for 1 ns;
    assert q = "0000" and r = "0000" severity failure;
    clk <= '0';
    wait for 1 ns;
    clk <= '1';
    wait for 1 ns;
    assert q = "0111" and r = "0111" severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;
