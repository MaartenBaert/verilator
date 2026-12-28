-- DESCRIPTION: Verilator: VHDL context clauses of several units in one file
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
package lt is
  function "<" (a, b : integer) return boolean;
  constant c : integer := 7;
  constant w : integer := 3;
end package lt;

package body lt is
  function "<" (a, b : integer) return boolean is
  begin
    return true;
  end function "<";
end package body lt;

package other is
  constant c : integer := 1;
end package other;

entity leaf is
  generic (n : integer := 0);
  port (i : in integer; q : out boolean; n_out : out integer);
end entity leaf;

entity t is
end entity t;

-- Only this entity and its architecture see the operator of `lt`
use work.lt.all;

entity neighbour is
  port (i : in integer; q : out boolean);
end entity neighbour;

architecture rtl of neighbour is
begin
  q <= i < 0;
end architecture rtl;

-- The context of an architecture holds for this architecture alone
use work.other.all;

architecture rtl of leaf is
begin
  q <= i < c;
  n_out <= n;
end architecture rtl;

architecture sim of t is
  component leaf is
    generic (n : integer := 0);
    port (i : in integer; q : out boolean; n_out : out integer);
  end component leaf;
  signal i : integer := 5;
  signal q_leaf, q_neighbour, q_own : boolean;
  signal n : integer;
begin
  u_leaf : leaf port map (i => i, q => q_leaf, n_out => n);
  u_neighbour : entity work.neighbour port map (i => i, q => q_neighbour);
  q_own <= i < 0;

  check : process
  begin
    wait for 1 ns;
    assert not q_leaf report "operator of a neighbour in an architecture" severity failure;
    assert q_neighbour report "own operator" severity failure;
    assert not q_own report "operator of a configuration in its architecture" severity failure;
    assert n = 10 report "generic map of a configuration" severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;

-- The context of a configuration holds for the maps in it, not for the architecture
use work.lt.all;

configuration cfg of t is
  for sim
    for u_leaf : leaf
      use entity work.leaf(rtl) generic map (n => c + w);
    end for;
  end for;
end configuration cfg;
