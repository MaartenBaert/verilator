-- DESCRIPTION: Verilator: use clauses and aliases of blocks, generates and subprogram bodies
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package p is
  constant c : integer := 5;
  constant tab : bit_vector(0 to 3) := "0110";
  type color_t is (red, green, blue);
  function twice(x : integer) return integer;
end package;

package body p is
  function twice(x : integer) return integer is
  begin
    return 2 * x;
  end function;
end package body;

package q is
  constant c : integer := 9;
  constant d : integer := 7;
end package;

entity t is end entity;

architecture rtl of t is
  constant d : integer := 1;
  signal n, o1, o2, o3, o4, o5, o6 : integer := 0;
  -- Folded into a constant
  function single(x : integer) return integer is
    use work.p.all;
  begin
    return x + c;
  end function;
  function folded(x : integer) return integer is
    use work.p.c, work.p.twice;
    variable r : integer := c;
  begin
    r := twice(r) + x;
    return r;
  end function;
  -- Run as statements
  function looped(x : integer) return integer is
    use work.p.all;
    variable r : integer := 0;
  begin
    for i in tab'range loop
      if tab(i) = '1' and i <= x then
        r := r + c;
      end if;
    end loop;
    return r;
  end function;
  -- What the architecture declares hides a name of a use clause (IEEE 1076-2008 12.4)
  function hidden return integer is
    use work.q.all;
  begin
    return c * 10 + d;
  end function;
  procedure proc(x : integer; signal s : out integer) is
    use work.p.all;
    variable v : color_t := green;
  begin
    s <= twice(x) + color_t'pos(v);
  end procedure;
  constant c1 : integer := single(1);
  constant c2 : integer := folded(1);
begin
  b1 : block
    use work.p.all;
    signal s : color_t := blue;
    alias dbl is twice [integer return integer];
    component unused is
    end component;
  begin
    o1 <= c + dbl(n) + color_t'pos(s);
  end block;
  b2 : block
    use work.q.c;
  begin
    o2 <= c + n;
  end block;
  g1 : for i in 1 to 1 generate
    use work.p.all;
    signal v : bit_vector(3 downto 0) := "0100";
    alias top : bit_vector(1 downto 0) is v(3 downto 2);
  begin
    o3 <= c + i when top(0) = '1' else 0;
  end generate;
  g2 : if c1 = 6 generate
    use work.q.all;
    alias m : integer is n;
  begin
    o4 <= c + m;
  end generate;
  o5 <= looped(n);
  proc(n, o6);
  process
    variable v : integer;
  begin
    wait for 1 ns;
    assert c1 = 6 and c2 = 11 and hidden = 91 severity failure;
    assert o1 = 7 and o2 = 9 and o3 = 6 and o4 = 9 and o5 = 0 and o6 = 1 severity failure;
    n <= 2;
    wait for 1 ns;
    assert o1 = 11 and o2 = 11 and o3 = 6 and o4 = 11 and o5 = 10 and o6 = 5 severity failure;
    v := looped(1) + folded(n) + single(n);
    assert v = 5 + 12 + 7 severity failure;
    std.env.finish;
    wait;
  end process;
end architecture;
