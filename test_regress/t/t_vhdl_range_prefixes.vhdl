-- DESCRIPTION: Verilator: VHDL ranges of a scalar subtype and of a function result
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity;

architecture a of t is
  subtype idx is integer range 1 to 3;
  signal v : bit_vector(0 to 3) := (idx'range => '1', others => '0');
  signal x : bit := '0';

  function g(b : bit) return bit_vector is
  begin
    return "0" & b & "01";
  end function;
  function last(b : bit) return integer is
    variable r : integer := -1;
  begin
    for i in g(b)'range loop
      r := r + i + 1;
    end loop;
    return r;
  end function;
begin
  process
  begin
    wait for 1 ns;
    assert v = "0111" severity failure;
    assert last(x) = 9 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
