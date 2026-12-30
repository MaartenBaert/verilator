-- DESCRIPTION: Verilator: VHDL generic package with values of any type
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package gp is
  generic (
    v : std_logic_vector(7 downto 0);
    u : unsigned;
    type t;
    c : t;
    s : string := "ab";
    r : real := 1.5;
    d : time := 3 ns;
    b : boolean := true;
    l : std_logic := '1');
  constant W : integer := u'length + v'length;
  constant INVERTED : std_logic_vector(7 downto 0) := not v;
  constant OF_T : t := c;
  function add(x : unsigned) return unsigned;
  function text return string;
  function flag return boolean;
end;

package body gp is
  function add(x : unsigned) return unsigned is
  begin
    return x + u;
  end;
  function text return string is
  begin
    return s & integer'image(W);
  end;
  function flag return boolean is
  begin
    return b and l = '1' and r < 2.0 and d < 4 ns;
  end;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
package p1 is new work.gp generic map (v => x"a5", u => "00101", t => integer, c => 7);

-- The same types and default for an entity
entity sub is
  generic (type t; v : t; w : t);
  port (same : out boolean);
end;

architecture test of sub is
begin
  same <= v = w;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end;

architecture test of t is
  type e is (e0, e1, e2);
  type volt is range 0.0 to 5.0;
  constant Z : std_logic_vector(7 downto 0) := x"0f";
  package p2 is new work.gp generic map (v => Z, u => unsigned(Z(3 downto 0)), t => e, c => e2,
                                         s => "xyz", r => 2.0 * 2.0, d => 5 us, b => false);
  package p3 is new work.gp generic map (v => (others => '1'), u => to_unsigned(3, 6), t => volt,
                                         c => 2.5, l => '0');
  package p4 is new work.gp generic map (v => (7 => '1', others => '0'), u => "1", t => bit_vector(1 to 3),
                                         c => "101");
  signal q : unsigned(4 downto 0) := "00011";
  signal same : bit_vector(0 to 2);
  signal s0, s1, s2 : boolean;
begin
  i0 : entity work.sub generic map (t => volt, v => 2.5, w => 2.5) port map (same => s0);
  i1 : entity work.sub generic map (t => e, v => e1, w => e2) port map (same => s1);
  i2 : entity work.sub generic map (t => integer, v => 4, w => 4) port map (same => s2);
  process
  begin
    wait for 1 ns;
    assert work.p1.INVERTED = x"5a" and p2.INVERTED = x"f0" and p3.INVERTED = x"00"
      and p4.INVERTED = x"7f" severity failure;
    assert work.p1.W = 13 and p2.W = 12 and p3.W = 14 and p4.W = 9 severity failure;
    assert work.p1.OF_T = 7 and p2.OF_T = e2 and p3.OF_T = 2.5 and p4.OF_T = "101"
      severity failure;
    assert work.p1.add(q) = 8 and p2.add(q) = 18 and p3.add(q) = 6 severity failure;
    assert work.p1.text = "ab13" and p2.text = "xyz12" severity failure;
    assert work.p1.flag and not p2.flag and not p3.flag and p4.flag severity failure;
    assert s0 and not s1 and s2 severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end;
