-- DESCRIPTION: Verilator: VHDL units that only a Verilog module of a library needs
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package bridge is  -- Not the component of that name
end package bridge;

entity leaf is
  port (q : out bit);
end entity leaf;

architecture rtl of leaf is
begin
  q <= '1';
end architecture rtl;

entity leaf2 is
  port (q : out bit);
end entity leaf2;

architecture rtl of leaf2 is
begin
  q <= '1';
end architecture rtl;

entity t is
end entity t;

architecture sim of t is
  component \Bridge\ is
    port (q : out bit);
  end component;
  component other is
    port (q : out bit);
  end component;
  signal a, b : bit;
begin
  u : \Bridge\ port map (q => a);
  v : other port map (q => b);
  check : process
  begin
    wait for 1 ns;
    assert a = '1' and b = '1' severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;

configuration config of t is
  for sim
    for v : other
      use entity work.configured;
    end for;
  end for;
end configuration config;
