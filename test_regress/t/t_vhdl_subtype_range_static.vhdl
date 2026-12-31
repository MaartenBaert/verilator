-- DESCRIPTION: Verilator: values that just fit their subtype, and ones outside it that no elaboration gives
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package ranges is
  type level is (e0, e1, e2, e3);
  subtype middle is level range e1 to e2;
  subtype upper is level range e3 downto e2;
  subtype unit_real is real range 0.0 to 1.0;
  subtype neg_real is real range -1.0 to 0.0;
  subtype down_real is real range 1.0 downto -1.0;
  subtype lc is character range 'a' to 'z';
  subtype only_true is boolean range true to true;
  subtype one is bit range '1' to '1';
  subtype weak is std_ulogic range 'W' to 'H';
  subtype dc is std_ulogic range '-' to '-';
  subtype uninit is std_ulogic range 'U' to 'U';
  subtype z is std_ulogic range 'Z' to 'Z';
  subtype short is time range 0 ns to 100 ns;
  constant c1 : middle := e2;
  constant c2 : upper := e2;
  constant c3 : unit_real := 1.0;
  constant c4 : neg_real := -1.0;
  constant c5 : down_real := -0.5;
  constant c6 : lc := 'q';
  constant c7 : only_true := true;
  constant c8 : one := '1';
  constant c9, c10 : weak := 'L';
  constant c11 : dc := '-';
  constant c12 : uninit := 'U';
  constant c13 : z := 'Z';
  constant c14 : short := 100 ns;
  constant c15 : delay_length := 5 sec;
  constant c16 : integer := -2147483648;
  constant c17 : severity_level := failure;
  constant c18 : time := -3 ns;
  function pick (n : integer) return integer;
end package ranges;

package body ranges is
  function pick (n : integer) return integer is
    constant k : positive := n - 1;
    variable v : integer range 0 to 5 := k;
  begin
    return v;
  end function pick;
end package body ranges;

library ieee;
use ieee.std_logic_1164.all;
use work.ranges.all;

-- No instance takes these defaults
entity sub is
  generic (
    w : positive := 0;
    m : middle := e0;
    r : unit_real := 2.0;
    c : lc := 'A'
  );
  port (q : out integer);
end entity sub;

architecture rtl of sub is
  signal s : integer range 0 to w - 1 := w - 1;
begin
  q <= s + level'pos(m);
end architecture rtl;

library ieee;
use ieee.std_logic_1164.all;
use work.ranges.all;

entity t is
  generic (n : integer := 1);
end entity t;

architecture sim of t is
  constant off : boolean := false;
  signal s1 : middle := e1;
  signal s2 : unit_real := 0.5;
  signal s3 : lc := 'z';
  signal s4 : weak := 'H';
  signal s5 : integer range 10 downto 3 := 10;
  signal q, q2, q3 : integer;
  function f (n : integer) return integer is
    constant k : positive := n;
    variable x : middle := level'val(n);
  begin
    return k + level'pos(x);
  end function f;
begin
  u : entity work.sub generic map (w => 4, m => e1, r => 0.25, c => 'b') port map (q => q);
  g : if n > 1 generate
    signal bad : integer range 0 to 3 := 7;
    constant c : middle := e0;
    constant r : unit_real := 9.0;
  begin
    v : entity work.sub port map (q => open);
  end generate g;
  p : process
    variable v : integer range 0 to 3 := 3;
    variable w : middle := e2;
  begin
    if off then
      q2 <= f(0);
      q3 <= pick(1);
    else
      q2 <= f(1);
      q3 <= pick(3);
    end if;
    wait for 1 ns;
    assert q = 4 and q2 = 2 and q3 = 2 and s5 = 10 and v = 3 and w = e2 severity failure;
    assert s1 = e1 and s2 = 0.5 and s3 = 'z' and s4 = 'H' severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process p;
end architecture sim;
