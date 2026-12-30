-- DESCRIPTION: Verilator: VHDL packages that need the body or an instance of another one
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
package calc is
  constant width : integer;
  function square (x : integer) return integer;
end package calc;

package table is
  generic (size : integer);
  constant last : integer := work.calc.square(size) - 1;
  type row is array (0 to last) of bit;
end package table;

package small is new work.table generic map (size => 2);

use work.calc.all;

-- What it needs of `calc` is in the body, further down
package config is
  constant total : integer := square(3) + width;
  constant rows : integer := work.small.last;
  subtype pair is work.small.row;
end package config;

entity t is
end entity t;

package body calc is
  constant width : integer := 6;

  function square (x : integer) return integer is
    variable r : integer := 0;
  begin
    for i in 1 to x loop
      r := r + x;
    end loop;
    return r;
  end function square;
end package body calc;

architecture sim of t is
  signal p : work.config.pair := "0110";
begin
  check : process
  begin
    wait for 1 ns;
    assert work.config.total = 15 report "constant and function of a later body" severity failure;
    assert work.config.rows = 3 report "constant of an instance" severity failure;
    assert p'length = 4 and p(1) = '1' report "type of an instance" severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;
