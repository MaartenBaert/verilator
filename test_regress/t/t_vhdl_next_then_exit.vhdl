-- DESCRIPTION: Verilator: an exit after a next, and literals beside operands of type bit
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is end entity;

architecture rtl of t is
  function same(x : bit) return bit is
  begin
    return x;
  end function;
  signal limit : integer := 2;
  signal b : bit := '1';
  signal v, w, x : bit_vector(1 to 3);
begin
  v(1) <= same(b) and '1';
  v(2) <= v(1) and same(b);
  v(3) <= b xor '1';
  w <= v and '1';
  x <= '1' xor v;
  process
    variable count : integer := 0;
  begin
    wait for 1 ns;
    -- An iteration that a next ends does not reach the exit
    for i in 0 to 5 loop
      next when i = limit;
      exit when i >= limit and i < 3;
      count := count + 1;
    end loop;
    assert count = 5 severity failure;
    for i in 0 to 5 loop
      if i = limit then
        next;
      end if;
      exit when i >= limit and i < 4;
      count := count + 1;
    end loop;
    assert count = 7 severity failure;
    assert v = "110" and w = "110" and x = "001" severity failure;
    std.env.finish;
    wait;
  end process;
end architecture;
