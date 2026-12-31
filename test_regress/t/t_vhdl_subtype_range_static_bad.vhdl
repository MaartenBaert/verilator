-- DESCRIPTION: Verilator: static values outside the range of a scalar subtype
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
  subtype binary is std_ulogic range '0' to '1';
end package ranges;

library ieee;
use ieee.std_logic_1164.all;
use work.ranges.all;

entity sub is
  generic (
    w : positive;
    m : middle;
    r : unit_real;
    c : lc;
    l : binary;
    d : short
  );
  port (q : out bit);
end entity sub;

architecture rtl of sub is
begin
  q <= '1';
end architecture rtl;

library ieee;
use ieee.std_logic_1164.all;
use work.ranges.all;

entity t is
  generic (
    n : integer := 4;
    m : middle := e1;
    l : one := '1';
    r : unit_real := 0.5;
    d : short := 1 ns
  );
  port (
    q : out natural := -2;
    p : out bit
  );
end entity t;

architecture rtl of t is
  signal s1 : middle := e0;
  signal s2 : unit_real := 1.5;
  signal s3 : lc := 'A';
  signal s4 : one := '0';
  signal s5 : only_true := false;
  signal s6 : integer range 3 downto 1 := n;
  signal s7 : natural := -1;
  signal s8 : binary := 'X';
  signal s9 : short := 101 ns;
  shared variable v : integer range 0 to 3 := 4;
  constant c1 : middle := e3;
  constant c2 : lc := 'A';
  constant c3 : unit_real := -0.1;
  constant c4 : short := -1 ns;
begin
  u : entity work.sub
    generic map (
      w => 0,
      m => e3,
      r => 1.25,
      c => 'Z',
      l => 'Z',
      d => 1 us
    )
    port map (q => p);
  pr : process
    variable x : middle := e0;
  begin
    q <= 1;
    wait;
  end process pr;
end architecture rtl;
