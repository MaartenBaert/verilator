-- DESCRIPTION: Verilator: a type is the one that its declaration makes visible
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package k is
  type state is (idle, run, done);
  subtype word is std_logic_vector(15 downto 0);
  subtype vec is word;
  type small is range 0 to 3;
  type unsigned is array (natural range <>) of integer;
  type rec is record
    a : word;
    s : state;
  end record;
end package;

package k2 is
  type state is (off, sleep, idle, awake);
  subtype word is bit_vector(3 downto 0);
end package;

-- What a package uses is not visible to who uses the package
use work.k2.all;

package user is
  constant first : state := sleep;
  constant bits : word := "1010";
  function next_state(s : state) return state;
end package;

package body user is
  function next_state(s : state) return state is
    subtype awake_ones is state range idle to awake;
  begin
    if s = off then
      return awake_ones'low;
    end if;
    return state'succ(s);
  end function;
end package body;

package gp is
  generic (type element; zero : element);
  type list is array (0 to 3) of element;
  function filled(e : element; n : integer) return list;
end package;

package body gp is
  function filled(e : element; n : integer) return list is
    variable out_v : list := (others => zero);
  begin
    for i in list'range loop
      if i < n then
        out_v(i) := e;
      end if;
    end loop;
    return out_v;
  end function;
end package body;

-- The actual of a generic type by its expanded name
use work.k.all;

package small_list is new work.gp generic map (element => work.k.small, zero => 0);

use work.k.all;

package state_list is new work.gp generic map (element => work.k.state, zero => work.k.idle);

library ieee;
use ieee.std_logic_1164.all;

entity t is
end entity;

architecture sim of t is
  type word is range 0 to 9;
  subtype positive is integer range -5 to 5;
  type pair is array (1 to 2) of std_logic;
  type unsigned is record
    x : integer;
  end record;
  signal clk : std_logic := '0';
  signal w : work.k.vec := x"1234";
  signal blk : integer := 0;
  constant r : work.k.rec := (a => x"beef", s => work.k.run);
  constant p : positive := -3;

  -- Types of one name, each in its scope
  function nested(i : integer) return integer is
    subtype byte is std_logic_vector(i - 1 downto 0);
    function inner return integer is
      subtype byte is std_logic_vector(2 * i downto 0);
      variable v : byte;
    begin
      return v'length;
    end function;
    variable v : byte;
  begin
    if i > 1 then
      return 100 * nested(i - 1) + 10 * inner + v'length;
    end if;
    return 10 * inner + v'length;
  end function;
begin
  b : block
    -- Hides the type of the architecture, and names it before that
    constant last : word := word'high;
    type word is array (0 to integer(last)) of integer;
    signal inner : word;
  begin
    blk <= inner'length;
  end block;

  process
    use work.k.all;
    variable s : state := idle;  -- That of k only
    variable u : work.k2.state := work.k2.idle;
    variable small_v : small;
    variable str : pair := "10";
    variable n : unsigned := (x => 7);
    variable array_v : work.k.unsigned(0 to 1) := (3, 4);
    variable list : work.small_list.list;
    variable states : work.state_list.list;
    variable bits : std_logic_vector(3 downto 0) := "0110";
    variable at : integer := 3;
    variable level : std_ulogic;
  begin
    wait for 1 ns;
    assert work.k.state'pos(done) = 2 and work.k2.state'pos(u) = 2 severity failure;
    assert work.k.small'high = 3 and work.k.word'length = 16 and work.k.vec'left = 15
      severity failure;
    assert work.k2.state'pos(work.user.first) = 1 and work.user.bits = "1010" severity failure;
    u := work.user.next_state(work.k2.off);
    assert work.k2.state'pos(u) = 2 and work.k2.state'pos(work.user.next_state(u)) = 3
      severity failure;
    assert word'high = 9 and p = -3 and positive'low = -5 severity failure;
    assert w = x"1234" and w'length = 16 and r.a = x"beef" and r.s = run severity failure;
    assert str(1) = '1' and str'length = 2 and n.x = 7 severity failure;
    assert array_v(0) + array_v(1) = 7 severity failure;
    assert nested(2) = 100 * 31 + 52 severity failure;
    assert blk = 10 severity failure;
    small_v := 2;
    list := work.small_list.filled(small_v, 2);
    assert list(1) = 2 and list(2) = 0 severity failure;
    states := work.state_list.filled(done, 3);
    assert states(2) = done and states(3) = idle severity failure;
    -- The positions of the levels in std_ulogic
    assert std_ulogic'pos('0') = 2 and std_logic'pos('1') = 3 and bit'pos('1') = 1
      severity failure;
    assert std_ulogic'pos(bits(at)) = 2 and std_ulogic'pos(bits(at - 1)) = 3 severity failure;
    level := std_ulogic'val(at);
    assert level = '1' and std_ulogic'val(at - 1) = '0' and std_ulogic'val(2) = '0'
      severity failure;
    report "done";
    std.env.finish;
  end process;
end architecture;
