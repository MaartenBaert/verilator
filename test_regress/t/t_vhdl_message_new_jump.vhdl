-- DESCRIPTION: Verilator: VHDL messages with a jump after them, and the end of the simulation, in logic on a loop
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
  function low(v : unsigned(7 downto 0)) return unsigned;
  function high(f : unsigned(7 downto 0)) return unsigned;
  function part(x : unsigned(7 downto 0); n : natural) return unsigned;
  procedure seek(x : unsigned(7 downto 0); r : inout natural);
end package;

package body p is
  function low(v : unsigned(7 downto 0)) return unsigned is
  begin
    if v > 99 then
      report "low " & integer'image(to_integer(v));
      return v xor x"55";
    end if;
    return v;
  end function;
  function high(f : unsigned(7 downto 0)) return unsigned is
  begin
    if f(0) = '1' then
      report "high " & integer'image(to_integer(f));
      return f + 1;
    end if;
    return f;
  end function;
  -- The index range of the result depends on n
  function part(x : unsigned(7 downto 0); n : natural) return unsigned is
  begin
    if n > 0 then
      return x(n + 1 downto n);
    end if;
    assert x(7) = '0' report "part " & integer'image(to_integer(x));
    return x(1 downto 0);
  end function;
  procedure seek(x : unsigned(7 downto 0); r : inout natural) is
  begin
    for i in 0 to to_integer(x(2 downto 0)) loop
      if r mod 5 = 3 then
        report "seek " & integer'image(i);
        return;
      end if;
      r := r + 1;
    end loop;
    r := r + 7;
  end procedure;
end package body;

library ieee;
use ieee.numeric_std.all;

entity pass is
  port (i : in unsigned(1 downto 0); o : out unsigned(1 downto 0));
end entity;

architecture a of pass is
begin
  o <= i;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.p.all;

entity t is
end entity;

architecture a of t is
  signal x, b1, y1, z1, b2, y2, z2, b3, y3, z3, b4, y4, z4 : unsigned(7 downto 0) := x"00";
  signal m, n : unsigned(1 downto 0) := "00";
  signal c, q, d : std_ulogic := '0';
  signal count, late : natural := 0;
  signal g, h, k : std_ulogic := '0';
  signal e1, e2 : unsigned(7 downto 0) := x"00";
begin
  -- exit, next and return
  p1 : process (all)
    variable r : natural;
  begin
    r := 0;
    for i in 0 to to_integer(x(7 downto 5)) loop
      if x(i) = '1' then
        report "exit " & integer'image(i);
        exit;
      end if;
      r := r + 3;
    end loop;
    for i in 0 to to_integer(x(6 downto 5)) loop
      if x(i) = '0' then
        report "next " & integer'image(i);
        next;
      end if;
      r := r + 16;
    end loop;
    seek(x, r);
    y1 <= to_unsigned(r, 8);
    z1 <= b1 + 1;
  end process;
  b1 <= y1 xor x"01";
  -- An end of the simulation that never comes
  p2 : process (all)
    variable i : natural;
  begin
    assert x /= 255 report "bad x" severity failure;
    case x(1 downto 0) is
      when "00" => y2 <= x;
      when "01" | "10" => y2 <= x + 1;
      when "11" => y2 <= x + 2;
      when others => report "bad case" severity failure;
    end case;
    i := 0;
    while i < to_integer(x(3 downto 0)) loop
      i := i + 1;
      if i > 20 then
        report "too far" severity failure;
      end if;
    end loop;
    z2 <= b2 + i;
  end process;
  b2 <= y2 xor x"01";
  -- Concurrent statements
  (z3, y3) <= unsigned'(high(b3) & low(x));
  b3 <= y3 xor x"01";
  m <= part(x, to_integer(x(1 downto 0)));
  u : entity work.pass port map (i => part(x, to_integer(x(3 downto 2))), o => n);
  -- The same text from iterations that are unrolled, and from two calls
  p4 : process (all)
    variable r, s : natural;
  begin
    for i in 0 to 3 loop
      if x(7 - i) = '1' then
        report "bits";
      end if;
    end loop;
    r := 1;
    s := 1;
    seek(x, r);
    seek(x, s);
    y4 <= to_unsigned(r + s, 8);
    z4 <= b4 + 1;
  end process;
  b4 <= y4 xor x"01";
  -- A state machine on the way of a clock
  p5 : process (all)
  begin
    case x(1 downto 0) is
      when "00" | "10" => c <= '0';
      when "01" | "11" => c <= '1';
      when others => report "bad state" severity failure;
    end case;
  end process;
  d <= x(1);
  p6 : process (c)
  begin
    if rising_edge(c) then
      q <= d;
      count <= count + 1;
    end if;
  end process;
  -- A latch on the way of a clock, whose messages read what it drives, also in another way
  p7 : process (all)
  begin
    if x(0) = '1' then
      g <= x(1);
    end if;
    assert g = '0' or x(2) = '0' report "gated";
  end process;
  h <= not g;
  p8 : process (x)
  begin
    if x(1) = '1' then
      k <= x(3);
    end if;
    if h = '1' and k = '1' then
      report "latches";
    end if;
  end process;
  p9 : process (g)
  begin
    if rising_edge(g) then
      late <= late + count;
    end if;
  end process;
  -- All values come with the end of the simulation
  p10 : process (all)
  begin
    if x = 255 then
      e1 <= e2;
      report "never" severity failure;
    end if;
  end process;
  e2 <= e1 + 1;
  process
  begin
    for i in 0 to 15 loop
      wait for 1 ns;
      x <= to_unsigned(i * 37 mod 255, 8);
      wait for 1 ns;
      report "values " & to_hstring(x & y1 & z1 & y2 & z2 & y3 & z3 & y4 & z4) & " "
        & to_string(m & n & q) & " " & integer'image(count)
        & " " & std_ulogic'image(g) & std_ulogic'image(k) & " " & integer'image(late) & " " & to_hstring(e1 & e2);
    end loop;
    wait for 1 ns;
    std.env.finish;
  end process;
end architecture;
