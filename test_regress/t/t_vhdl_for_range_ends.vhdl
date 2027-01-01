-- DESCRIPTION: Verilator: a loop that runs at run time ends at the last integer
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity;

architecture test of t is
  constant high_c : integer := integer'high;
  constant low_c : integer := integer'low;
  signal zero : integer := 0;
begin
  process
    variable n, last : integer;
  begin
    wait for 1 ns;
    n := 0;
    for i in high_c - 2 + zero to high_c loop
      n := n + 1;
      last := i;
      assert n < 4 severity failure;
    end loop;
    assert n = 3 and last = high_c severity failure;

    n := 0;
    for i in low_c + 1 + zero downto low_c + zero loop
      n := n + 1;
      last := i;
      assert n < 3 severity failure;
      next when n = 2;
    end loop;
    assert n = 2 and last = low_c severity failure;

    -- A loop that waits is not unrolled, although its range is static
    n := 0;
    for i in high_c - 1 to high_c loop
      n := n + 1;
      assert n < 3 severity failure;
      wait for 1 ns;
    end loop;
    assert n = 2 severity failure;

    -- Null ranges
    for i in 1 to zero loop
      assert false severity failure;
    end loop;
    for i in high_c - zero to low_c loop
      assert false severity failure;
    end loop;
    for i in zero - 1 downto zero loop
      assert false severity failure;
    end loop;

    -- The bound has its value from before the loop
    n := 3;
    for i in 1 to n loop
      n := n + 2;
    end loop;
    assert n = 9 severity failure;
    wait;
  end process;
end architecture;
