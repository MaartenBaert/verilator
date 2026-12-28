-- DESCRIPTION: Verilator: names, operators and values that no declaration fits
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package p is
  type rec_t is record
    a : bit_vector(1 downto 0);
    b : bit;
  end record;
end package;

package gp is
  generic (g : integer; type t);
end package;

package no_actual is new work.gp generic map (t => bit);
package no_type is new work.gp generic map (g => 1);
package no_generic is new work.gp generic map (g => 1, t => bit, h => 2);

use work.p.all;

entity sub is
  generic (n : integer);
  port (r : in rec_t; v : in bit_vector(3 downto 0));
end entity;

architecture rtl of nosuch is
begin
end architecture;

use work.p.all;

entity t is
  port (i : in bit; n : in integer; v : in bit_vector(3 downto 0); o : out bit; b : out boolean);
end entity;

architecture rtl of t is
  attribute count : notype;
  attribute undeclared of v : signal is "true";
  attribute width : integer;
  attribute width of i : signal is "4";
  subtype no_element is rec_t(c(1 downto 0));
  constant twice : integer := 1;
  constant twice : integer := 2;
  constant r1 : rec_t := (a => "00", c => '0');
  constant r2 : rec_t := (a => "00");
  constant r3 : rec_t := (1 => "00", others => '0');
  constant n1 : integer := work.p.nosuch;
  constant self : integer := self;
  alias a : bit is a;
  type words_t is array (0 to 1) of bit_vector(3 downto 0);
  signal words : words_t;
  function f return integer is
  begin
    return 1;
  end function;
  procedure proc(constant n : in integer) is
  begin
  end procedure;
begin
  b <= words < ("0000", "1111");
  b <= n and n;
  b <= not n = 1;
  o <= v'width;
  o <= f;
  o <= v(i);
  o <= v(0, 1);
  o <= n(0);
  o <= i.a;
  o <= v(true to 1);
  o <= proc(1);
  o <= bit(n);
  f(1);
  proc(i);
  u1 : entity work.sub port map (r => r1, v => v);
  u2 : entity work.sub generic map (n => 1) port map (r.c => i, v => v);
  u3 : entity work.sub generic map (n => 1) port map (r1, v, i);
  u4 : entity work.sub generic map (m => 1) port map (r => r1, w => v);
  u5 : entity work.sub generic map (n => 1) port map (r.b(0) => i, v => n);
  u6 : nocomponent port map (v => v);
  u7 : words port map (v => v);

  process (nosignal, i)
  begin
    if v then
      o <= reject 1 inertial '1' after 3;
    end if;
    case r1 is
      when others => null;
    end case;
    for k in n loop
      wait until i = '1' for 5;
    end loop;
    b <= i'stable(3);
    assert i;
    report n severity 1;
  end process;
end architecture;
