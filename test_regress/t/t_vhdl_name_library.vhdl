-- DESCRIPTION: Verilator: VHDL library that is not work
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The other file is read into library names in a VHDL analyzer
library names;
use names.lib_pkg.all;

entity t is
end entity;

architecture a of t is
  signal q : integer;
  signal m : mode_t := on_line;
  signal w : integer := names.lib_pkg.width;
begin
  u_names : entity names.names port map (q => q);

  chk : process
  begin
    wait for 1 ns;
    assert q = width and w = 5 report "library" severity failure;
    assert m = on_line report "literal" severity failure;
    report "PASSED";
    std.env.finish;
  end process;
end architecture;
