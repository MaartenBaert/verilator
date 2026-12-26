-- DESCRIPTION: Verilator: VHDL attribute specifications of a wrong name or class
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- IEEE 1076-2008 7.2

entity t is
  port (a : in integer := 0);
end entity;

architecture rtl of t is
  attribute keep : string;
  attribute count : notype;
  signal s : integer;
  attribute keep of noname : signal is "true";
  attribute keep of s : variable is "true";
  attribute keep of early : signal is "true";
  attribute undeclared of s : signal is "true";
  attribute count of s : signal is novalue;
  signal early : integer;
  function f return integer is
  begin
    return 1;
  end function;
  attribute keep of f : procedure is "true";
  -- Legal, except that the port belongs to the entity
  attribute keep of s, early : signal is "true";
  attribute keep of p_label : label is "true";
  attribute keep of f[return integer] : function is "true";
  attribute keep of all : signal is "true";
  attribute keep of rtl : architecture is "true";
  attribute keep of a : signal is "true";
begin
  p_label : process
  begin
    wait;
  end process;
end architecture;
