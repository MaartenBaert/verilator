-- DESCRIPTION: Verilator: VHDL values without the length of their target
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Each marked value has the base type of its target and another length. GHDL refuses the
-- literals and stops the others at run time.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity child is
  generic (W : natural := 4);
  port (c : in std_logic; q : out std_logic_vector(W - 1 downto 0));
end entity;

architecture rtl of child is
begin
  q <= "0000" when c = '1' else (others => '1');  -- Wrong with the actual 8
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (clk : in std_logic; a : in std_logic_vector(7 downto 0); u : in unsigned(3 downto 0));
end entity;

architecture rtl of t is
  type rec_t is record
    v : std_logic_vector(3 downto 0);
    n : integer;
  end record;
  type mem_t is array (0 to 1) of std_logic_vector(3 downto 0);
  subtype nibble_t is std_logic_vector(3 downto 0);
  function pattern(n : natural) return std_logic_vector is
    variable r : std_logic_vector(7 downto 0) := "0000000";
  begin
    r := "000000";
    r(3 downto 0) := "00000";
    return r;
  end function;
  function byte(n : natural) return nibble_t is
  begin
    return "00000000";
  end function;
  signal f0, f1 : std_logic_vector(7 downto 0);
  signal s0, s1, s2, s3, s4, s5, s6, s7, s8 : std_logic_vector(7 downto 0);
  signal u0, u1, u2 : unsigned(7 downto 0);
  signal init : std_logic_vector(3 downto 0) := "000";
  signal rec : rec_t;
  signal mem, mem2 : mem_t;
begin
  f0 <= pattern(1);
  f1 <= "0000" & byte(1);
  s0 <= "000";
  s1 <= "0000" when clk = '1' else a;
  with clk select s2 <= "0000" when '1', a when others;
  s3 <= a(6 downto 1) & '0';
  s4 <= not a(3 downto 0);
  s5 <= mem(0);
  s6 <= "0000" & nibble_t'("000");
  s7 <= a after 1 ns, "0000" after 2 ns;
  u0 <= u + 1;
  u1 <= to_unsigned(3, 4);
  u2 <= resize(u, 9);
  rec <= (v => "000", n => 1);
  mem <= ("000", "0000");
  mem2 <= (others => "000");

  process (clk)
    procedure local(n : natural) is
      variable v : std_logic_vector(7 downto 0) := "0000";
    begin
      v := a(6 downto 0);
    end procedure;
    variable v : std_logic_vector(7 downto 0);
    variable s : string(1 to 4);
  begin
    v := x"000";
    local(1);
    s := "abc";
    if rising_edge(clk) then
      s8 <= "000000000";
    end if;
  end process;

  u_child : entity work.child generic map (W => 8) port map (c => clk, q => open);
end architecture;
