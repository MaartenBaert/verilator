-- DESCRIPTION: Verilator: VHDL left operand that reports, of a condition that the right one decides
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity;

architecture a of t is
  signal i : integer := 0;
  signal o : integer;

  function big(v : integer) return boolean is
  begin
    assert v < 2 report "big " & integer'image(v) severity note;
    return v > 1;
  end function;
begin
  process
  begin
    for k in 0 to 3 loop
      i <= k;
      wait for 1 ns;
      if big(i) and false then
        o <= 1;
      elsif not (big(i + 10) or true) then
        o <= 2;
      else
        o <= 3;
      end if;
      wait for 1 ns;
      assert o = 3 severity failure;
    end loop;
    report "pass";
    wait;
  end process;
end architecture;
