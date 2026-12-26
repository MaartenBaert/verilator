-- DESCRIPTION: Verilator: an external constant, and force and release of an external signal
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity s is
  generic (g : integer := 3);
end entity;

architecture a of s is
  signal q : integer := 3;
  signal d : integer := 0;
  constant c : integer := g * 2;
begin
end architecture;

entity t is
end entity;

architecture a of t is
begin
  x : entity work.s generic map (g => 5);

  process
  begin
    <<signal x.d : integer>> <= 1;
    wait;
  end process;

  process
  begin
    wait for 1 ns;
    assert <<constant x.c : integer>> = 10 report "external constant" severity failure;
    assert <<signal x.q : integer>> = 3 report "external signal" severity failure;
    <<signal x.q : integer>> <= force 5;
    <<signal x.d : integer>> <= force 9;
    wait for 1 ns;
    assert <<signal x.q : integer>> = 5 report "forced" severity failure;
    assert <<signal x.d : integer>> = 9 report "driven, forced" severity failure;
    <<signal .t.x.q : integer>> <= release;
    <<signal x.d : integer>> <= release;
    wait for 1 ns;
    assert <<signal x.d : integer>> = 1 report "back to its driver" severity failure;
    report "All Finished";
    std.env.finish;
  end process;
end architecture;
