-- DESCRIPTION: Verilator: unsupported constructs in every unit that the top does not need
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package outer is
  type ptr is access integer;
  package inner is
    constant c : integer := 3;
  end package inner;
  package second is
    constant c : integer := 3;
  end second;
  function f (n : integer; m : integer := (3)) return integer;
  attribute x : integer;
  attribute x of f : function is 3;
end;

library ieee;
use ieee.std_logic_1164.all;

package body outer is
  function f (n : integer; m : integer := (3)) return integer is
  begin
    if n = 1 then
      return 1;
    end if;
    return 2;
  end f;
end package body;

package p1 is
  type ptr is access integer;
end p1;

package body p1 is
end package body p1;

context ctx is
  library ieee;
  use ieee.std_logic_1164.all;
end context;

library ieee;
use ieee.std_logic_1164.all;

package p2 is
  constant k : std_ulogic := '1';
end;

library ieee;
context work.ctx;
use work.p2.all;

entity other is
  port (q : out bit);
  type ptr is access integer;
begin
  assert true;
end entity;

architecture rtl of other is
  type ptr is access integer;
  function f return integer is
  begin
    return 1;
  end;
  default clock is rising_edge(clk);
  signal default, vunit : bit;
begin
  default <= vunit;
  vunit <= '1';
  assert always vunit = '1';
end;

vunit v (other(rtl)) {
  assume always default = '1';
}

default clock is rising_edge(clk);

library ieee;
context work.ctx;
use work.p2.all;

entity t is
end;

architecture sim of t is
  signal q : std_logic := k;
begin
  check : process
  begin
    wait for 1 ns;
    assert q = '1' severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end;

package last is
  type ptr is access integer;
end;
