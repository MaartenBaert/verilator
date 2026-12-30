-- DESCRIPTION: Verilator: VHDL values that may stop the simulation, where nothing selects them
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity t;

architecture sim of t is
  signal i : integer := 0;
  signal o : boolean := true;
  signal p, q, r, s : integer;

  function steps(v : integer) return integer is
    variable z : integer := v;
  begin
    for k in 1 to 8 loop z := abs (z - k); end loop;
    return z;
  end function;

  function ratio(a, b : integer) return integer is
    variable r : integer := a / b;
  begin
    for k in 0 to 1 loop
      if r > 20 then return r - k; end if;
      r := r + 5;
    end loop;
    return r;
  end function;

  function positive_only(a : integer) return boolean is
  begin
    assert a > 0 report "not positive" severity failure;
    return a > 5;
  end function;

  -- Picks between the types that the context leaves
  function zero return boolean is begin return false; end function;
  function zero return bit is begin return '1'; end function;
begin
  o <= i /= 0 and 100 / i > 10;
  -- An operation that reads its operand more than once does not move the check out of the branch
  p <= abs (abs (abs (abs (abs (abs (abs (abs (100 / i - 1) - 2) - 3) - 4) - 5) - 6) - 7) - 8)
       when i /= 0 else -1;
  with i select q <=
    -1 when 0,
    abs (abs (abs (abs (abs (abs (abs (abs (100 / i - 1) - 2) - 3) - 4) - 5) - 6) - 7) - 8)
      when others;
  -- Neither does a function
  r <= ratio(100, i) when i /= 0 else -1;
  with i select s <= -1 when 0, ratio(100, i) when others;

  process
    variable count : integer := 0;
    variable b : bit;
    impure function touched return bit is
    begin
      count := count + 1;
      return '1';
    end function;
  begin
    for k in 0 to 3 loop
      i <= k * 5;
      wait for 1 ns;
      assert o = (k = 1) severity failure;
      assert k = 3 or (i = 0 or 100 mod i = 0) severity failure;
      assert (i = 0 nor 100 / i > 10) = (k > 1) severity failure;
      assert (i /= 0 nand ratio(100, i) > 20) = (k /= 1) severity failure;
      assert (i /= 0 and positive_only(i)) = (k > 1) severity failure;
      if i = 0 then
        assert p = -1 and q = -1 and r = -1 and s = -1 severity failure;
      else
        assert p = steps(100 / i) and q = p severity failure;
        assert r = ratio(100, i) and s = r severity failure;
      end if;
      if i /= 0
        and abs (abs (abs (abs (abs (abs (abs (abs (100 / i - 1) - 2) - 3) - 4) - 5) - 6) - 7) - 8)
            /= p then
        assert false severity failure;
      end if;
      if k >= 0 and i /= 0 and (100 / i > 10 or 100 mod i = 10) then
        assert k = 1 or k = 3 severity failure;
      else
        assert k = 0 or k = 2 severity failure;
      end if;
    end loop;
    b := zero and touched;
    assert b = '1' and count = 1 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture sim;
