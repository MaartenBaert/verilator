-- DESCRIPTION: Verilator: Verilog modules of a library for components of VHDL
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
end;

-- No file on the command line has the modules
architecture test of t is
  component T_VHDL_Foreign_Library_Leaf is
    port (a : in std_logic_vector(3 downto 0); y : out std_logic_vector(3 downto 0));
  end component;
  component other_name is
    port (a : in std_logic_vector(3 downto 0); y : out std_logic_vector(3 downto 0));
  end component;
  signal a, m, y : std_logic_vector(3 downto 0);
begin
  u : T_VHDL_Foreign_Library_Leaf port map (a, m);
  v : other_name port map (m, y);
  process
  begin
    a <= "0110";
    wait for 1 ns;
    assert m = "1001" and y = "0110" severity failure;
    a <= "0111";
    wait for 1 ns;
    assert m = "1000" and y = "0111" severity failure;
    report "All checks passed";
    std.env.finish;
  end process;
end;

configuration cfg of t is
  for test
    for v : other_name
      use entity work.t_vhdl_foreign_library_leaf;
    end for;
  end for;
end;
