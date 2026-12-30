-- DESCRIPTION: Verilator: objects with the names of literals
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package truth is
  constant true : boolean := false;
end package;

entity t is
end entity;

architecture sim of t is
  constant true : boolean := false;
  signal a, b, c : natural := 0;
begin
  g1 : if work.truth.true generate
    a <= 1;
  else generate
    a <= 2;
  end generate;
  g2 : if true generate
    b <= 1;
  else generate
    b <= 2;
  end generate;
  g3 : if work.truth.true or not sim.true generate
    c <= 1;
  else generate
    c <= 2;
  end generate;

  process
  begin
    wait for 1 ns;
    assert a = 2 and b = 2 and c = 1 severity failure;
    report "done";
    std.env.finish;
  end process;
end architecture;
