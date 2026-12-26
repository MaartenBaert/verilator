-- DESCRIPTION: Verilator: arrays of one type and size with different element lengths differ
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity;

architecture a of t is
  type grid_t is array (natural range <>, natural range <>) of integer;
  type rows_t is array (natural range <>) of bit_vector;

  function same(x, y : grid_t) return boolean is
  begin
    return x = y;
  end function;

  function same(x, y : rows_t) return boolean is
  begin
    return x = y;
  end function;
begin
  process
    variable wide : grid_t(1 to 2, 1 to 3) := (others => (others => 0));
    variable tall : grid_t(1 to 3, 1 to 2) := (others => (others => 0));
    variable moved : grid_t(5 to 6, 0 to 2) := (others => (others => 0));
    variable two : rows_t(0 to 1)(2 downto 0) := (others => "101");
    variable three : rows_t(0 to 2)(1 downto 0) := ("10", "11", "01");
    variable again : rows_t(1 to 2)(0 to 2) := (others => "101");
  begin
    assert not same(wide, tall) report "grid shape" severity failure;
    assert same(wide, moved) report "grid bounds" severity failure;
    assert not same(two, three) report "row length" severity failure;
    assert same(two, again) report "row bounds" severity failure;
    assert wide /= tall and two /= three report "/=" severity failure;
    report "All Finished";
    wait;
  end process;
end architecture;
