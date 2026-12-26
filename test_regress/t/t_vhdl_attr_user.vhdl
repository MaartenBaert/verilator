-- DESCRIPTION: Verilator: user-defined attributes read as values
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package p is
  attribute width : integer;
  attribute remark : string;
  constant c : integer := 3;
  attribute width of c : constant is c + 2;
  type state_t is (idle, run);
  attribute encoding : string;
  attribute encoding of state_t : type is "01";
end package;

library ieee;
use ieee.std_logic_1164.all;
use work.p.all;

entity t is
  generic (g : integer := 6);
  port (i : in bit := '1');
  attribute remark of t : entity is "top entity";
  attribute width of i : signal is g;
end entity;

architecture rtl of t is
  type corner_t is record
    x : integer;
    gain : real;
  end record;
  attribute corner : corner_t;
  attribute scale : real;
  attribute reset : state_t;
  attribute mask : bit_vector;
  attribute kind : string;
  -- Nothing reads this one
  attribute duration : time;
  attribute remark of rtl : architecture is "body";
  signal a, b : std_logic_vector(7 downto 0) := x"3C";
  signal n : integer := 2;
  signal s : state_t := idle;
  attribute width of a : signal is 4;
  attribute corner of a, b : signal is (x => 5, gain => 0.5);
  attribute scale of n : signal is 1.5;
  attribute reset of s : signal is run;
  attribute mask of a : signal is "0101";
  attribute duration of a : signal is 5 ns;
  signal part : std_logic_vector(a'width - 1 downto 0);
  signal total : integer;
  attribute width of others : signal is 7;
  attribute kind of all : signal is "sig" & "nal";
  function f(x : integer) return integer is
    attribute width of x : constant is 1;
    variable v : integer := x;
    attribute width of v : variable is 9;
  begin
    v := v * v'width;
    return v;
  end function;
begin
  part <= a(a'width - 1 downto 0);
  total <= n + b'width + c'width + i'width;
  g1 : if a'mask = "0101" generate
    attribute width of l : label is 11;
    signal inner : integer;
    attribute width of inner : signal is 12;
  begin
    inner <= n * inner'width;
    l : process (inner)
    begin
      assert inner = 24 or inner = 36 or now = 0 ns severity failure;
    end process;
  end generate;
  process
    variable v : integer;
    attribute width of v : variable is 8;
  begin
    wait for 1 ns;
    assert part = x"C" and total = 2 + 7 + 5 + 6 severity failure;
    assert t'remark = "top entity" and rtl'remark = "body" severity failure;
    assert state_t'encoding = "01" severity failure;
    assert a'kind = "signal" and n'kind = "signal" severity failure;
    assert a'corner.x = 5 and b'corner.gain * 2.0 = 1.0 severity failure;
    assert n'scale > 1.25 and s /= s'reset severity failure;
    case n is
      when s'width - 5 => v := v'width;
      when others => v := 0;
    end case;
    assert v = 8 severity failure;
    n <= 3;
    wait for 1 ns;
    assert total = 21 and f(n) = 27 severity failure;
    std.env.finish;
    wait;
  end process;
end architecture;
