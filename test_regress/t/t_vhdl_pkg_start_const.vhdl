-- DESCRIPTION: Verilator: constants of a package and its body that get their values at the start
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A value that depends on a signal is what the signal has at the start
package pk is
  signal s : integer := 3;
  signal d : integer range 5 to 9;
  constant c : integer := s;
  constant e : integer := c + d;
  impure function scaled(x : integer) return real;
  constant r : real := scaled(3);
  function sum(x : integer) return integer;
  constant total : integer := sum(c);
  constant later : integer;
  function hidden return integer;
end package;

package body pk is
  impure function scaled(x : integer) return real is
  begin
    return real(s) * real(x) + 0.5;
  end function;

  function sum(x : integer) return integer is
    variable n : integer := 0;
  begin
    for i in 1 to x loop
      n := n + i;
    end loop;
    return n;
  end function;

  constant later : integer := sum(s + 1);
  constant own : integer := sum(c + 2);

  function hidden return integer is
  begin
    return own;
  end function;
end package body;

use work.pk.all;

entity t is
end entity;

architecture test of t is
  constant here : integer := later + 1;
begin
  process
  begin
    wait for 1 ns;
    s <= 7;
    wait for 1 ns;
    assert c = 3 and e = 8 and total = 6 and later = 10 and hidden = 15 and here = 11
      severity failure;
    assert r = 9.5 severity failure;
    wait;
  end process;
end architecture;
