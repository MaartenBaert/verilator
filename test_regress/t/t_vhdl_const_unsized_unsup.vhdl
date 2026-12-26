-- DESCRIPTION: Verilator: VHDL constant whose element has a length only known at run time
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Each return of the function gives another length

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture a of t is
  type rec is record
    a : std_logic_vector;
  end record;
  signal s : std_logic := '0';
  function mk (n : std_logic) return rec is
  begin
    if n = '1' then
      return (a => "00");
    else
      return (a => "1");
    end if;
  end function;
  constant c : rec := mk(s);
begin
end architecture;
