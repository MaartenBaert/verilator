-- DESCRIPTION: Verilator: VHDL logic runs when anything that it reads changes
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Also a signal that a function reads in another design unit

entity held is
  port (i : in integer);
end entity;

architecture rtl of held is
  signal h : integer := 0;
begin
  h <= i;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture test of t is
  signal i : integer := 3;
  signal en : integer := 1;
  signal xa, xb, xc, xd, xe : integer;
  signal tri1, tri2 : std_logic;

  function level(x : integer) return std_logic is
  begin
    assert x /= 0 severity failure;
    if x > 4 then return '1'; end if;
    return '0';
  end function;

  impure function outside(x : integer) return integer is
  begin
    assert x /= 0 severity failure;
    return <<signal u.h : integer>> + x;
  end function;
begin
  u : entity work.held port map (i);
  xa <= outside(en) when en /= 0 else 7;
  with en select xb <= 7 when 0, outside(en) when others;
  process (all)
  begin
    if en /= 0 then xc <= outside(en); else xc <= 7; end if;
  end process;
  process (en)
  begin
    if en /= 0 then xd <= outside(en); else xd <= 7; end if;
  end process;
  xe <= outside(en) when en /= 0;  -- A latch

  -- An assignment with calls that may stop the simulation is a process, which may release its target
  tri1 <= level(i) when en = 2 else 'Z';
  with en select tri2 <= level(i) when 2, 'Z' when others;
  tri1 <= 'H';
  tri2 <= 'H';

  process
    procedure check(x, held : integer; driven : std_logic) is
    begin
      wait for 1 ns;
      assert xa = x report "xa " & integer'image(xa) severity failure;
      assert xb = x report "xb " & integer'image(xb) severity failure;
      assert xc = x report "xc " & integer'image(xc) severity failure;
      assert xd = x report "xd " & integer'image(xd) severity failure;
      assert xe = held report "xe " & integer'image(xe) severity failure;
      assert to_x01(tri1) = driven and to_x01(tri2) = driven severity failure;
    end procedure;
  begin
    check(4, 4, '1');
    en <= 0;
    check(7, 4, '1');
    en <= 2;
    check(5, 5, '0');
    i <= 8;
    check(10, 10, '1');
    i <= 4;
    check(6, 6, '0');
    en <= 1;
    check(5, 5, '1');
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
