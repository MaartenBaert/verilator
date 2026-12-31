-- DESCRIPTION: Verilator: generics that share a declaration
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity child is
  generic (
    a, b : integer range 0 to 9 := 4;
    c : integer := 1
  );
  port (q : out integer);
end entity child;

architecture rtl of child is
begin
  q <= a * 100 + b * 10 + c;
end architecture rtl;

package names is
  constant a : integer := 3;
end package names;

entity t is
  generic (
    x, y, z : integer := work.names.a;
    v, w : bit_vector(1 downto 0) := "10"
  );
end entity t;

architecture sim of t is
  constant a : integer := 7;
  signal q1, q2 : integer;
begin
  u1 : entity work.child generic map (a => a, b => 2) port map (q => q1);
  u2 : entity work.child generic map (b => x, c => y) port map (q => q2);
  check : process
  begin
    wait for 1 ns;
    assert x = 9 and y = 3 and z = 1 and v = "11" and w = "10" severity failure;
    assert q1 = 721 and q2 = 493 severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;
