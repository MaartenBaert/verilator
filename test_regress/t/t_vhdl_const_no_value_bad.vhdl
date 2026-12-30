-- DESCRIPTION: Verilator: VHDL constant in a package body without a value
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A deferred constant is one in a package declaration; anywhere else it needs a value.

package q is
end package;

package body q is
  constant c : integer;
end package body;

entity t is
end entity;

architecture a of t is
begin
end architecture;
