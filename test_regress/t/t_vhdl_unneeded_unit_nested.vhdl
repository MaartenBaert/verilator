-- DESCRIPTION: Verilator: a component of a library module that is declared in a generate in a block
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity leaf is
  port (q : out bit);
end entity leaf;

architecture rtl of leaf is
begin
  q <= '1';
end architecture rtl;

entity t is
end entity t;

architecture sim of t is
  signal q : bit;
begin
  b : block is
  begin
    g : if true generate
      component \Bridge\ is
        port (q : out bit);
      end component;
    begin
      u : \Bridge\ port map (q => q);
    end generate g;
  end block b;
  check : process
  begin
    wait for 1 ns;
    assert q = '1' severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;
