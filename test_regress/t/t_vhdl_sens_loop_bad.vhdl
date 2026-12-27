-- DESCRIPTION: Verilator: VHDL process that feeds itself without a clock
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end;

architecture sim of t is
  signal a : bit := '0';
  signal n : integer := 0;
begin
  process (a) begin  -- Reads n, so synthesis makes a loop of it
    n <= n + 1;
  end process;
  process begin
    wait for 1 ns;
    a <= '1';
    wait for 1 ns;
    report "not reached, n=" & integer'image(n);
    std.env.finish;
    wait;
  end process;
end;
