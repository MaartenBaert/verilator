-- DESCRIPTION: Verilator: VHDL values of another length in branches that constants keep from running
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A value without the length of its target is an error only where it is assigned, so a branch
-- for another value of a generic may hold one (IEEE 1076-2008 9.3.6). No instance has the
-- default value of W, which does not fit the constant and the alias of the child.
library ieee;
use ieee.std_logic_1164.all;

entity child is
  generic (W : natural := 1);
  port (
    c : in std_logic;
    a : in std_logic_vector(W - 1 downto 0);
    q0, q1, q2, q3, q4, q5, q6, q7 : out std_logic_vector(W - 1 downto 0)
  );
end entity;

architecture rtl of child is
  function fill(n : natural) return std_logic_vector is
    variable r : std_logic_vector(n - 1 downto 0);
  begin
    if n = 4 then
      r := "0110";
    else
      r := (others => '1');
    end if;
    return r;
  end function;
  constant c_pattern : std_logic_vector(W - 1 downto 0) := "11001010";
  alias a_up : std_logic_vector(0 to 7) is a;
begin
  q7 <= c_pattern when c = '0' else a_up(4 to 7) & "0000";
  q0 <= "0101" when W = 4 else "01010101" when W = 8 else (others => '0');
  q1 <= "0101" when c = '1' and W = 4 else (others => '1');
  with W select q2 <= "0011" when 4, "00110011" when 8, (others => '0') when others;
  g_wide : if W = 8 generate
    q3 <= "11110000";
  end generate;
  g_other : if W /= 8 generate
    q3 <= (others => '0');
  end generate;
  process (c, a)
  begin
    if W = 4 then
      q4 <= "1001";
    elsif W = 8 and c = '1' then
      q4 <= "10011001";
    else
      q4 <= a;
    end if;
    case W is
      when 4 => q5 <= "0001";
      when 8 => q5 <= "00000001";
      when others => q5 <= (others => '0');
    end case;
  end process;
  q6 <= fill(W);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity pad is
  generic (W : natural := 8);
  port (
    a : in std_logic_vector(W - 1 downto 0);
    l, r, c, f, v, m : out std_logic_vector(7 downto 0)
  );
end entity;

-- The padding of a full width has no elements
architecture rtl of pad is
  function zeros(n : natural) return std_logic_vector is
  begin
    return (n - 1 downto 0 => '0');
  end function;
  function ones(n : natural) return std_logic_vector is
    variable res : std_logic_vector(n - 1 downto 0) := (others => '1');
  begin
    return res;
  end function;
  constant c_pad : std_logic_vector(7 downto W) := (others => '1');
begin
  l <= (7 downto W => '0') & a;
  r <= a & (7 - W downto 0 => '0');
  c <= a & (not c_pad);
  f <= a & zeros(8 - W);
  v <= std_logic_vector(unsigned(a) & unsigned(ones(8 - W)));
  process (a)
    variable t : std_logic_vector(7 downto 0) := a & c_pad;
  begin
    t := a(W - 1 downto W - 2) & zeros(8 - W) & a(W - 3 downto 0);
    m <= t;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture sim of t is
  signal c : std_logic := '1';
  signal a : std_logic_vector(7 downto 0) := x"a7";
  signal q0, q1, q2, q3, q4, q5, q6, q7, l8, r8, c8, f8, v8, m8 : std_logic_vector(7 downto 0);
  signal l4, r4, c4, f4, v4, m4 : std_logic_vector(7 downto 0);
begin
  u_child : entity work.child generic map (W => 8)
    port map (c => c, a => a, q0 => q0, q1 => q1, q2 => q2, q3 => q3, q4 => q4, q5 => q5,
              q6 => q6, q7 => q7);
  u_pad8 : entity work.pad generic map (W => 8)
    port map (a => a, l => l8, r => r8, c => c8, f => f8, v => v8, m => m8);
  u_pad4 : entity work.pad generic map (W => 4)
    port map (a => a(3 downto 0), l => l4, r => r4, c => c4, f => f4, v => v4, m => m4);

  process
  begin
    wait for 1 ns;
    assert q0 = x"55" report "conditional" severity failure;
    assert q1 = x"ff" report "constant conjunct" severity failure;
    assert q2 = x"33" report "selected" severity failure;
    assert q3 = x"f0" report "generate" severity failure;
    assert q4 = x"99" report "if" severity failure;
    assert q5 = x"01" report "case" severity failure;
    assert q6 = x"ff" report "function" severity failure;
    assert q7 = x"70" report "constant and alias" severity failure;
    assert l8 = x"a7" and r8 = x"a7" report "null padding" severity failure;
    assert c8 = x"a7" and f8 = x"a7" and v8 = x"a7" and m8 = x"a7" report "null operand"
      severity failure;
    assert c4 = x"70" and f4 = x"70" and v4 = x"7f" and m4 = x"43" report "operand"
      severity failure;
    assert l4 = x"07" and r4 = x"70" report "padding" severity failure;
    c <= '0';
    wait for 1 ns;
    assert q4 = x"a7" and q7 = x"ca" report "else" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
