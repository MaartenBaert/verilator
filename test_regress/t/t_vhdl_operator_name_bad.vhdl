-- DESCRIPTION: Verilator: operator symbols as names of what cannot be that operator
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
  port (a : in bit; y : out bit);
end entity t;

architecture rtl of t is
  function three (a, b, c : bit) return bit is
  begin
    return a and b and c;
  end function three;
  function "plus" (a, b : bit) return bit is
  begin
    return a and b;
  end function "plus";
  function "not" (a, b : bit) return bit is
  begin
    return a and b;
  end function "not";
  procedure "or" (a, b : bit) is
  begin
  end procedure "or";
  alias "+" is a;
  alias "and" is three [bit, bit, bit return bit];
  alias "plus" is three [bit, bit, bit return bit];
begin
  y <= a;
end architecture rtl;
