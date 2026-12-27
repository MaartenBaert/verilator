-- DESCRIPTION: Verilator: VHDL subprogram call with a right operand of unknown type that has an effect
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The predefined "and" for bit does not call `touched` here, but the one of the design does. A
-- literal and an overloaded function do not tell which one it is.

entity t is
  port (clk : in bit; o : out bit; n : out integer);
end entity t;

architecture rtl of t is
  function "and"(a, b : bit) return bit is
  begin
    if a = '1' then return b; end if;
    return '0';
  end function;
begin
  process (clk)
    variable count : integer := 0;
    impure function touched return bit is
    begin
      count := count + 1;
      return '1';
    end function;
    impure function touched return boolean is
    begin
      count := count + 1;
      return true;
    end function;
  begin
    if clk'event and clk = '1' then
      o <= '0' and touched;
      n <= count;
    end if;
  end process;
end architecture rtl;
