-- DESCRIPTION: Verilator: The units of another VHDL library
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package lib_pkg is
  constant width : integer := 5;
  type mode_t is (off, on_line);
end package;

entity names is
  port (q : out integer);
end entity;

architecture a of names is
begin
  q <= work.lib_pkg.width;
end architecture;
