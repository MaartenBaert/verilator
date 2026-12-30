-- DESCRIPTION: Verilator: processes of VHDL whose output comes back through Verilog
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

-- Each bit of y depends on the one below, without a loop. A run of the process has to see
-- the last value of z, not what y has halfway.
entity shift is
  port (a, z : in std_logic_vector(3 downto 0); y : out std_logic_vector(3 downto 0));
end;
architecture rtl of shift is
begin
  process (all)
  begin
    y <= "1111";
    y(1) <= z(0);
    y(2) <= z(1) xor a(2);
    y(3) <= z(2);
    y(0) <= a(0);
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end;

architecture test of t is
  component pass is
    port (a : in std_logic_vector(3 downto 0); y : out std_logic_vector(3 downto 0));
  end component;
  component around is
    port (a : in std_logic_vector(3 downto 0); y : out std_logic_vector(3 downto 0));
  end component;
  signal a, y, z, y2 : std_logic_vector(3 downto 0) := "0000";
begin
  u_shift : entity work.shift port map (a, z, y);
  u_pass : pass port map (y, z);
  u_around : around port map (a, y2);
  process
    variable want : std_logic_vector(3 downto 0);
  begin
    for i in 0 to 20 loop
      a <= "0" & (a(1) xor a(2)) & (a(0) xnor a(2)) & a(1);
      wait for 1 ns;
      want := (a(0) xor a(2)) & (a(0) xor a(2)) & a(0) & a(0);
      assert y = want severity failure;
      assert y2 = want severity failure;
    end loop;
    report "All checks passed";
    std.env.finish;
  end process;
end;
