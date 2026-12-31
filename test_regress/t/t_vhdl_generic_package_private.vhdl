-- DESCRIPTION: Verilator: VHDL subprograms that only the body of a generic package has
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

package t_step_pkg is
  generic (n : integer);
  procedure add(q : out integer; a : integer);
  procedure add_twice(q : out integer; a : integer);
  function sum(a : integer) return integer;
end package;

package body t_step_pkg is
  procedure deep(q : out integer; a : integer) is
  begin
    q := a + n;
  end procedure;
  procedure own(q : out integer; a : integer) is
  begin
    deep(q, a);
  end procedure;
  function plus(a : integer) return integer is
  begin
    return a + n;
  end function;
  procedure add(q : out integer; a : integer) is
  begin
    own(q, a);
  end procedure;
  procedure add_twice(q : out integer; a : integer) is
    variable half : integer;
  begin
    add(half, a);
    add(q, half);
  end procedure;
  function sum(a : integer) return integer is
  begin
    return plus(plus(a));
  end function;
end package body;

package t_six_pkg is new work.t_step_pkg generic map (n => 6);

entity t is
end entity;

architecture sim of t is
  package seven is new work.t_step_pkg generic map (n => 7);
  package eight is new work.t_step_pkg generic map (n => 8);
  signal s : integer := 1;
begin
  process
    variable v : integer;
  begin
    for i in 1 to 3 loop
      s <= i;
      wait for 1 ns;
      work.t_six_pkg.add(v, s);
      assert v = i + 6 severity failure;
      work.t_six_pkg.add_twice(v, s);
      assert v = i + 12 severity failure;
      seven.add(v, s);
      assert v = i + 7 severity failure;
      seven.add_twice(v, s);
      assert v = i + 14 severity failure;
      eight.add_twice(v, s);
      assert v = i + 16 severity failure;
      assert seven.sum(s) = i + 14 and eight.sum(s) = i + 16 severity failure;
    end loop;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
