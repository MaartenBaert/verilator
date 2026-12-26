-- DESCRIPTION: Verilator: VHDL names that are visible in less usual ways
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Each name below is visible, though not by a declaration of the same region before it

context ctx is
  library ieee;
  use ieee.std_logic_1164.all;
  use ieee.numeric_std.all;
end context;

package p is
  type state_t is (idle, busy);
  type rec_t is record
    idle, len : integer;
  end record;
  constant deferred : integer;
  function late(x : integer) return integer;
end package;

package body p is
  constant deferred : integer := 40;
  function late(x : integer) return integer is
  begin
    return x + deferred;
  end function;
end package body;

package gen is
  generic (n : integer);
  constant twice : integer := 2 * n;
end package;

entity child is
  generic (w : integer := 4);
  port (d : in bit_vector(w - 1 downto 0); q : out integer);
end entity;

architecture a of child is
begin
  q <= d'length;
end architecture;

package comps is
  component child is
    generic (w : integer := 4);
    port (d : in bit_vector(w - 1 downto 0); q : out integer);
  end component;
end package;

context work.ctx;
-- The package, not what it declares
use work.p;

entity t is
  constant from_entity : integer := 7;
end entity;

architecture a of t is
  attribute keep : string;
  attribute keep of chk : label is "true";
  package gen3 is new work.gen generic map (n => 3);
  alias kind_t is work.p.state_t;
  subtype idx_t is integer range 0 to 3;
  type arr_t is array (idx_t) of integer;
  constant from_entity_copy : integer := from_entity;
  signal n : integer := 5;
  signal rec : p.rec_t := (len => 2, idle => 1);
  signal arr : arr_t := (1 => 9, others => 0);
  signal u : unsigned(3 downto 0) := to_unsigned(12, 4);
  signal len, clen : integer;

  -- Mutual recursion needs a declaration before the body
  function odd(x : integer) return boolean;
  function even(x : integer) return boolean is
  begin
    if x = 0 then
      return true;
    end if;
    return odd(x - 1);
  end function;
  function odd(x : integer) return boolean is
  begin
    if x = 0 then
      return false;
    end if;
    return even(x - 1);
  end function;

  -- Never called: a use clause of its own, and the literals of an alias of a type
  function uncalled(s : kind_t; k : integer := from_entity) return integer is
    use work.p.all;
    variable r : rec_t;
  begin
    r := (idle | len => k);
    if s = busy then
      return late(x => r.idle);
    end if;
    return integer'(deferred);
  end function;
begin
  u_direct : entity work.child port map (d => "1010", q => len);
  u_comp : component work.comps.child generic map (w => 6) port map (d => "000000", q => clen);

  b_inner : block
    -- The outer n, then the inner one
    constant m : integer := from_entity;
    signal n : integer := m + 1;
  begin
    chk_inner : process
    begin
      assert n = 8 report "block" severity failure;
      wait;
    end process;
  end block;

  g_false : if false generate
    -- An index out of range is no error in code that is not elaborated
    len <= arr(9);
    p_dead : process
      variable l : std.textio.line;
      variable k : integer;
    begin
      -- Expanded names
      len <= p_dead.k + a.from_entity_copy + t.from_entity;
      std.textio.write(l, string'("x"));
      wait until rising_edge(u(7));
    end process;
  end generate;

  chk : process
    variable n : integer := 0;
  begin
    wait for 1 ns;
    assert len = 4 and clen = 6 report "instances" severity failure;
    assert p.late(2) = 42 report "deferred constant" severity failure;
    assert gen3.twice = 6 report "package instance" severity failure;
    assert rec.idle = 1 and rec.len = 2 report "record elements" severity failure;
    assert arr(1) = 9 and arr(0) = 0 report "array choice" severity failure;
    assert to_integer(u) = 12 report "context" severity failure;
    assert even(4) and not odd(4) report "recursion" severity failure;
    for i in 0 to 1 loop
      inner : for k in 0 to 3 loop
        next inner when k = 1;
        n := n + i;
      end loop;
    end loop;
    assert n = 3 report "loops" severity failure;
    report "PASSED";
    std.env.finish;
  end process;
end architecture;
