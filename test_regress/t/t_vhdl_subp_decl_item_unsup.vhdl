-- DESCRIPTION: Verilator: VHDL package in a subprogram declarative part
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A package declaration is legal in a subprogram declarative part

entity t is
  port (o : out bit);
end entity t;

architecture rtl of t is
  function f return bit is
    package p is
      constant c : integer := 1;
    end package;
  begin
    return '1';
  end function f;
begin
end architecture rtl;
