-- DESCRIPTION: Verilator: VHDL messages of combinational logic read two parts of a process, one of which depends on the other outside
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2027 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package p is
  function f(x : unsigned; s : string) return unsigned;
  function idx(x : unsigned) return natural;
  procedure say(x : unsigned);
end package;

package body p is
  function f(x : unsigned; s : string) return unsigned is
  begin
    assert x < 9 report "f of " & s & " sees " & integer'image(to_integer(x));
    return x + 1;
  end function;
  function idx(x : unsigned) return natural is
  begin
    if x = 6 then
      report "index of 6";
    end if;
    return to_integer(x(1 downto 0));
  end function;
  procedure say(x : unsigned) is
  begin
    if x = 7 then
      report "say 7";
    end if;
  end procedure;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.p.all;

entity t is
end entity;

architecture a of t is
  type arr is array (0 to 3) of unsigned(7 downto 0);
  signal x, b1, y1, z1, b2, y2, z2, b3, z3, b4, z4, l4, b5, y5, z5 : unsigned(7 downto 0) := x"00";
  signal m3 : arr;
begin
  -- values with calls that have messages
  p1 : process (all)
  begin
    y1 <= f(x, "x");
    z1 <= f(b1, "b");
  end process;
  b1 <= y1 xor x"01";
  -- a variable in both parts, and a message that reads the signals
  p2 : process (all)
    variable v, w : unsigned(7 downto 0);
  begin
    v := f(x, "x2");
    w := b2 + 2;
    for i in 0 to 2 loop
      v := v + i;
    end loop;
    y2 <= v;
    z2 <= w;
    say(v);
    if y2 = 10 and z2 = 13 then
      report "signals";
    end if;
  end process;
  b2 <= y2 xor x"01";
  -- a message in an index of the target
  p3 : process (all)
  begin
    m3 <= (others => x"00");
    m3(idx(x)) <= x;
    z3 <= b3 + 1;
  end process;
  b3 <= m3(2) + m3(1);
  -- a latch
  p4 : process (all)
  begin
    if x(0) = '1' then
      l4 <= x;
    else
      report "closed " & integer'image(to_integer(l4));
    end if;
    z4 <= b4 + 1;
  end process;
  b4 <= l4 + 1;
  -- the message reads both parts
  p5 : process (all)
    variable u, v : unsigned(7 downto 0);
  begin
    u := f(b5, "b5");
    v := x + 1;
    y5 <= v;
    z5 <= b5 + 1;
    if v > 3 and u > 9 then
      report "v " & integer'image(to_integer(v)) & " u " & integer'image(to_integer(u));
    end if;
  end process;
  b5 <= y5 xor x"01";
  process
  begin
    for i in 0 to 12 loop
      wait for 1 ns;
      x <= to_unsigned(i, 8);
      wait for 1 ns;
      report "values "
        & to_hstring(y1 & z1 & y2 & z2 & z3 & l4 & z4 & y5 & z5 & m3(0) & m3(1) & m3(2) & m3(3));
    end loop;
    wait for 1 ns;
    std.env.finish;
  end process;
end architecture;
