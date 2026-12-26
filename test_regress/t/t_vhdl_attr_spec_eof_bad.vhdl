-- DESCRIPTION: Verilator: VHDL attribute specification that is cut off
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity;

architecture a of t is
  attribute keep : string;
  function f(x : integer) return integer is
  begin
    return x;
  end function;
  attribute keep of f[integer return integer
