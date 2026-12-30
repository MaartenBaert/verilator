-- DESCRIPTION: Verilator: VHDL: instances share a module only if their generics are the same
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package pk is
  type rr is record
    a : bit_vector;
  end record;
  type va is array (natural range <>) of bit_vector;
  type ints is array (integer range <>) of integer;
  subtype from2 is integer range 2 to 4;
  subtype from1 is integer range 1 to 4;
  subtype real1 is real range 1.0 to 2.0;
  subtype real2 is real range 1.5 to 2.0;
end package;

-- A text with bounds of its own, and two that could run into each other in a key
entity str is
  generic (s1 : string; s2 : string := "xyz");
  port (o : out integer);
end entity;
architecture a of str is
begin
  o <= s1'left * 1000 + s1'length * 100 + s2'length * 10 + character'pos(s1(s1'right)) mod 10;
end architecture;

use work.pk.all;
entity rec is
  generic (g : rr);
  port (o : out integer);
end entity;
architecture a of rec is
begin
  o <= g.a'left * 10 + g.a'right;
end architecture;

use work.pk.all;
entity arr is
  generic (g : va; k : ints);
  port (o : out integer);
end entity;
architecture a of arr is
begin
  o <= g'left * 1000 + g(g'left)'left * 100 + g(g'left)'right * 10 + k'left + k'length;
end architecture;

entity vec is
  generic (g : bit_vector; h : bit_vector(g'range));
  port (o : out integer);
end entity;
architecture a of vec is
begin
  o <= g'length + h'left * 10 + bit'pos(h(h'left)) * 100;
end architecture;

-- Initial value of a generic type
entity ini is
  generic (type t);
  port (o : out t);
end entity;
architecture a of ini is
  signal s : t;
begin
  o <= s;
end architecture;

-- Index ranges inside a generic type
entity shape is
  generic (type t; function f (x : t) return integer);
  port (a : in t; o : out integer);
end entity;
architecture a of shape is
begin
  o <= f(a);
end architecture;

use work.pk.all;
entity t is
end entity;
architecture a of t is
  function name (n : integer) return string is
  begin
    if n = 1 then
      return "ab";
    end if;
    return "abcd";
  end function;
  function f (x : rr) return integer is
  begin
    return x.a'left * 10 + x.a'right;
  end function;
  function f (x : va) return integer is
  begin
    return x(x'left)'left * 10 + x(x'left)'right;
  end function;

  constant s5 : string(5 to 8) := "abcd";
  constant s1 : string(1 to 4) := "abcd";
  subtype r1 is rr(a(3 downto 0));
  subtype r2 is rr(a(0 to 3));
  subtype v1 is va(0 to 1)(3 downto 0);
  subtype v2 is va(1 to 2)(0 to 3);
  constant cr1 : r1 := (a => "1010");
  constant cr2 : r2 := (a => "1010");
  constant cv1 : v1 := ("1010", "0101");
  constant cv2 : v2 := ("1010", "0101");
  constant i1 : ints(-1 to 1) := (1, 2, 3);
  constant i2 : ints(2 downto 0) := (1, 2, 3);
  signal sr1 : r1 := cr1;
  signal sr2 : r2 := cr2;
  signal sv1 : v1 := cv1;
  signal sv2 : v2 := cv2;

  signal o : ints(1 to 23);
  signal p1 : from2;
  signal p2 : from1;
  signal q1 : real1;
  signal q2 : real2;
begin
  u1 : entity work.str generic map (s5) port map (o(1));
  u2 : entity work.str generic map (s1) port map (o(2));
  u3 : entity work.str generic map (name(1), "") port map (o(3));
  u4 : entity work.str generic map (name(2), "a") port map (o(4));
  u5 : entity work.str generic map (s1 => "a|s2=b", s2 => "c") port map (o(5));
  u6 : entity work.str generic map (s1 => "a", s2 => "b|s2=c") port map (o(6));
  u7 : entity work.rec generic map (cr1) port map (o(7));
  u8 : entity work.rec generic map (cr2) port map (o(8));
  u9 : entity work.arr generic map (cv1, i1) port map (o(9));
  u10 : entity work.arr generic map (cv2, i1) port map (o(10));
  u11 : entity work.arr generic map (cv2, i2) port map (o(11));
  u12 : entity work.vec generic map ("0111", "0111") port map (o(12));
  u13 : entity work.vec generic map ("000111", "000111") port map (o(13));
  u14 : entity work.vec generic map (cv2(1), "1010") port map (o(14));
  u15 : entity work.vec generic map (cr1.a, "1010") port map (o(15));
  u16 : entity work.shape generic map (r1, f) port map (sr1, o(16));
  u17 : entity work.shape generic map (r2, f) port map (sr2, o(17));
  u18 : entity work.shape generic map (v1, f) port map (sv1, o(18));
  u19 : entity work.shape generic map (v2, f) port map (sv2, o(19));
  u20 : entity work.ini generic map (from2) port map (p1);
  u21 : entity work.ini generic map (from1) port map (p2);
  u22 : entity work.ini generic map (real1) port map (q1);
  u23 : entity work.ini generic map (real2) port map (q2);
  o(20) <= p1;
  o(21) <= p2;
  o(22) <= integer(q1 * 10.0);
  o(23) <= integer(q2 * 10.0);

  process
    constant want : ints(1 to 23)
      := (5430, 1430, 1208, 1410, 1618, 1167, 30, 3, 302, 1032, 1035, 4, 6, 104, 134, 30, 3, 30, 3,
          2, 1, 10, 15);
  begin
    wait for 1 ns;
    for i in want'range loop
      assert o(i) = want(i) report integer'image(i) & ": " & integer'image(o(i)) severity error;
    end loop;
    assert o = want severity failure;
    report "done";
    std.env.finish;
  end process;
end architecture;
