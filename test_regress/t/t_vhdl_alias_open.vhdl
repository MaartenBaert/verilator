-- DESCRIPTION: Verilator: VHDL aliases that take the index range of an object
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The mark of an alias is that of an unconstrained array, or the subtype of an object, in each
-- declarative part. The object may be declared just before the alias.

package p is
  type array_t is array (natural range <>) of bit_vector(1 downto 0);
  type open_t is array (natural range <>) of bit_vector;
  subtype pair_t is open_t(0 to 1);
  type rec_t is record
    u : bit_vector;
    n : integer;
  end record;
  constant c : bit_vector(5 downto 2) := "0110";
  alias c_open : bit_vector is c;
  alias c_same : c'subtype is c;
  constant c_left : integer := c_open'left;
  signal s : bit_vector(0 to 3) := "0011"; alias s_open : bit_vector is s;
end package;

entity child is
  port (d : in bit_vector; q : out bit_vector(3 downto 0); l : out integer);
  alias d_open : bit_vector is d;
end entity;

architecture rtl of child is
  alias d_same : d'subtype is d;
begin
  q <= d_open;
  l <= d_same'left;
end architecture;

use work.p.all;

entity t is
end entity;

architecture rtl of t is
  signal v : bit_vector(7 downto 4) := "0101";
  signal w : bit_vector(0 to 3) := "0011";
  signal m : array_t(3 to 4) := ("01", "10");
  signal u : open_t(0 to 1)(3 downto 2) := ("01", "10");
  signal r : rec_t(u(6 to 7)) := ("01", 5);
  signal bits : v'element := '1';

  alias v_open : bit_vector is v;
  alias v_as_w : w'subtype is v;
  alias w_as_v : v'subtype is w;
  alias v_part : bit_vector is v(6 downto 5);
  alias m_open : array_t is m;
  alias m_last : m'element is m(4);
  alias u_open : open_t is u;
  alias u_pair : pair_t is u;
  alias r_open : rec_t is r;
  alias r_same : r'subtype is r;

  signal child_q : bit_vector(3 downto 0);
  signal child_l : integer;

  function lefts(x : bit_vector) return integer is
    variable y : bit_vector(2 downto 0) := "001"; alias y_open : bit_vector is y;
    alias x_same : x'subtype is x;
  begin
    return y_open'left * 10 + x_same'left;
  end function;

  function same(x : bit_vector) return bit_vector is
  begin
    return x;
  end function;
  -- A result type that is a name with parentheses, after a mark
  alias same_too is same [bit_vector return m(0)'subtype];
begin
  u_child : entity work.child port map (v, child_q, child_l);

  v_part <= "11" after 5 ns;

  b : block
    signal bs : bit_vector(3 to 5) := "101";
    alias bs_open : bit_vector is bs;
    signal next_to : bit_vector(bs_open'range) := "110";
    alias bs_down : bit_vector(2 downto 0) is bs;
  begin
    process
    begin
      wait for 1 ns;
      assert bs_open = "101" and bs_open'left = 3 and next_to'right = 5 severity failure;
      assert bs_down(2 downto 1) = "10" and bs_down(0) = '1' severity failure;
      wait;
    end process;
  end block;

  g : for k in 0 to 0 generate
    signal gs : bit_vector(3 to 5) := "100";
    alias gs_open : bit_vector is gs;
    alias gs_same : gs'subtype is gs;
  begin
    process
    begin
      wait for 1 ns;
      assert gs_open = "100" and gs_open'left = 3 and gs_same'right = 5 severity failure;
      wait;
    end process;
  end generate;

  process
    variable a : bit_vector(3 to 5) := "100";
    variable other : bit_vector(9 downto 7);
    alias a_open : bit_vector is a;
    alias a_other : other'subtype is a;
    variable a_left : integer := a_other'left;
    alias m_here : array_t is m;
    procedure change is
    begin
      a_open(3) := '0';
      a_other(7) := '1';
    end procedure;
  begin
    wait for 1 ns;
    assert v_open = "0101" and v_open'left = 7 and v_open'right = 4 severity failure;
    assert not v_open'ascending severity failure;
    assert v_as_w = "0101" and v_as_w'left = 0 and v_as_w(1) = '1' and v_as_w(0) = '0'
      severity failure;
    assert w_as_v = "0011" and w_as_v'left = 7 and w_as_v(4) = '1' and w_as_v(7) = '0'
      severity failure;
    assert v_part = "10" and v_part'left = 6 and v_part'right = 5 severity failure;
    assert m_open(3) = "01" and m_open'left = 3 severity failure;
    assert m_last = "10" and m_last'left = 1 severity failure;
    assert u_open(1) = "10" and u_open(0)'left = 3 severity failure;
    assert u_pair(0) = "01" and u_pair(0)'left = 3 severity failure;
    assert r_open.u = "01" and r_open.u'left = 6 and r_open.n = 5 severity failure;
    assert r_same.u'right = 7 and bits = '1' severity failure;
    assert c_open = "0110" and c_open'left = 5 and c_same'right = 2 and c_left = 5
      severity failure;
    assert s_open = "0011" and s_open'right = 3 severity failure;
    assert child_q = "0101" and child_l = 7 severity failure;
    assert lefts(w) = 20 and lefts(v) = 27 and same_too(w) = "0011" severity failure;
    assert a_open'left = 3 and a_other(9) = '1' and a_left = 9 severity failure;
    assert m_here'left = 3 severity failure;
    change;
    assert a = "001" severity failure;
    wait for 10 ns;
    assert v = "0111" severity failure;
    wait;
  end process;
end architecture;
