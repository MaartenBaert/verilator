-- DESCRIPTION: Verilator: a generic subprogram left to its default
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package pack is
  generic (type t; function "+" (x, y : t) return t is <>);
  function add(x, y : t) return t;
end package;

package body pack is
  function add(x, y : t) return t is
  begin
    return x + y;
  end function;
end package body;

entity t is
end entity;

architecture a of t is
  package pack_int is new work.pack generic map (integer);
begin
end architecture;
