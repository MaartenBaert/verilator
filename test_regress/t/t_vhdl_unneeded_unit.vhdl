-- DESCRIPTION: Verilator: constructs that are not supported, in units that the top does not need
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

use std.textio.all;

entity bench is
end entity bench;

architecture sim of bench is
  signal n : integer;
begin
  -- Refused after parsing
  process
  begin
    wait until n = 3 or n'transaction = '1';
    wait on n for 1 ns;
    n <= 2 ** n;
  end process;
end architecture sim;

package shared_state is
  type cell is record
    value : integer;
    nextp : integer;
  end record cell;
  type ptr is access cell;
  shared variable head : ptr;
end package shared_state;

package leaf is
  constant width : natural := 4;
end package leaf;

-- Two of one name do not matter either
entity twice is
end entity twice;

entity twice is
  port (a : in bit);
end entity twice;

use work.leaf.all;

entity t is
end entity t;

architecture sim of t is
  signal x : bit_vector(width - 1 downto 0) := "0110";
begin
  check : process
  begin
    wait for 1 ns;
    assert x'length = 4 and x(1) = '1' severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;

entity unused is
  port (x : inout integer);
end entity unused;

architecture rtl of unused is
begin
  x <= work.shared_state.head.value + 2 ** x;
end architecture rtl;
