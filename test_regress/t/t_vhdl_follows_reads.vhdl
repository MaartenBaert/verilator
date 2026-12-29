-- DESCRIPTION: Verilator: VHDL logic runs when anything that it reads changes
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Also a driver that only starts or stops driving, and a signal that a function reads in another
-- design unit. The target of an assignment with alternatives may be 'Z' itself.

library ieee;
use ieee.std_logic_1164.all;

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
  signal sel : bit := '0';
  signal raw, other : std_logic;
  signal wires : std_logic_vector(1 downto 0);
  signal i : integer := 3;
  signal en : integer := 1;
  signal a, b, c, d, e, f1, g, h : integer;
  signal held_q : integer := 0;
  signal xa, xb, xc, xd : integer;
  signal waits : integer := 0;
  signal tri1, tri2 : std_logic;
  signal seen : integer := 0;

  function f(x : integer) return integer is
  begin
    assert x /= 0 severity failure;
    return x;
  end function;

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
  raw <= 'Z' when sel = '0' else '0';
  wires(0) <= '0';
  wires(1) <= 'Z' when sel = '0' else '0';

  a <= f(i) when raw = 'Z' else 7;
  with raw select b <= f(i) when 'Z', 7 when others;
  process (all)
  begin
    if raw = 'Z' then c <= i; else c <= 7; end if;
  end process;
  process (raw, i)
  begin
    if raw = 'Z' then d <= f(i); else d <= 7; end if;
  end process;
  process (i)  -- Not complete
  begin
    case raw is
      when 'Z' => e <= i;
      when others => e <= 7;
    end case;
  end process;
  process (all)  -- A driver itself
  begin
    if raw = 'Z' then other <= '1'; else other <= 'Z'; end if;
  end process;
  f1 <= 3 when other /= 'Z' else 7;
  process (wires)
  begin
    if wires(1) = 'Z' then g <= 3; else g <= 7; end if;
  end process;
  process
  begin
    if wires(1) = 'Z' then h <= 3; else h <= 7; end if;
    wait on wires(1);
  end process;
  held_q <= f(i) when raw /= 'Z';  -- A latch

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

  tri1 <= level(i) when sel = '1' else 'Z';
  with sel select tri2 <= level(i) when '1', 'Z' when '0';
  process (tri1, tri2)
  begin
    if tri1 = 'Z' and tri2 = 'Z' then seen <= 2;
    elsif tri1 = '1' and tri2 = '1' then seen <= 1;
    elsif tri1 = '0' and tri2 = '0' then seen <= 0;
    else seen <= -1;
    end if;
  end process;

  process
  begin
    wait on raw;
    waits <= waits + 1;
  end process;

  process
    procedure check(z, x, held : integer) is
    begin
      wait for 1 ns;
      assert a = z report "a " & integer'image(a) severity failure;
      assert b = z report "b " & integer'image(b) severity failure;
      assert c = z report "c " & integer'image(c) severity failure;
      assert d = z report "d " & integer'image(d) severity failure;
      assert e = z report "e " & integer'image(e) severity failure;
      assert f1 = z report "f1 " & integer'image(f1) severity failure;
      assert g = z report "g " & integer'image(g) severity failure;
      assert h = z report "h " & integer'image(h) severity failure;
      assert held_q = held report "held_q " & integer'image(held_q) severity failure;
      assert xa = x report "xa " & integer'image(xa) severity failure;
      assert xb = x report "xb " & integer'image(xb) severity failure;
      assert xc = x report "xc " & integer'image(xc) severity failure;
      assert xd = x report "xd " & integer'image(xd) severity failure;
    end procedure;
  begin
    wait for 1 ns;
    assert a = 3 and b = 3 and c = 3 and d = 3 and e = 3 and f1 = 3 and g = 3 and h = 3 severity failure;
    assert xa = 4 and xb = 4 and xc = 4 and xd = 4 severity failure;
    assert seen = 2 severity failure;
    sel <= '1';
    check(7, 4, 3);
    assert seen = 0 severity failure;
    sel <= '0';
    check(3, 4, 3);
    en <= 0;
    check(3, 7, 3);
    en <= 2;
    check(3, 5, 3);
    sel <= '1';
    check(7, 5, 3);
    i <= 8;
    wait for 1 ns;
    assert a = 7 and b = 7 and c = 7 and d = 7 and held_q = 8 severity failure;
    assert xa = 10 and xb = 10 and xc = 10 and xd = 10 severity failure;
    assert seen = 1 severity failure;
    assert waits >= 3 report integer'image(waits) severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
