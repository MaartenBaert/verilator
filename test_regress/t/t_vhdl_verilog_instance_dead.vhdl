-- DESCRIPTION: Verilator: Verilog instances of an entity with a generic without a default, which are not in the design
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity leaf is
  generic (n : integer);
  port (q : out bit);
end entity leaf;

architecture rtl of leaf is
begin
  q <= '1' when n = 7 else '0';
end architecture rtl;

entity t is
end entity t;

architecture sim of t is
  component child is
    port (q : out bit);
  end component;
  signal a, b : bit;
begin
  u0 : child port map (q => a);
  u1 : entity work.leaf generic map (n => 7) port map (q => b);
  check : process
  begin
    wait for 1 ns;
    assert a = '1' and b = '1' severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;
