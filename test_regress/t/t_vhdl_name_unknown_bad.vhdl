-- DESCRIPTION: Verilator: VHDL names that are not declared where they are used
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Code that is never elaborated is checked as well (IEEE 1076-2008 12.3)

package p is
  constant c : integer := 1;
  function pf return integer;
end package;

package body p is
  constant private : integer := 2;
  function pf return integer is
  begin
    return private + bodyless;
  end function;
end package body;

entity child is
end entity;

architecture a of child is
begin
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.p.all;

entity t is
end entity;

architecture a of t is
  constant early : integer := late;
  constant late : integer := 1;
  signal s_early : kind_t;
  type kind_t is (red, green);
  constant f_early : integer := f(1);
  signal i, j : integer := 0;
  signal v : std_logic_vector(3 downto 0);

  function f(a : integer) return integer is
  begin
    return a;
  end function;

  -- Never called
  function uncalled(a : integer; b : integer := nodefault) return integer is
    variable x : notype;
    subtype sub_t is integer range 0 to nobound;
    type rec_t is record
      a : nofieldtype;
    end record;
  begin
    case a is
      when nochoice => return private;
      when others => return noresult;
    end case;
  end function;

  procedure uncalled_proc is
    variable x : integer;
  begin
    noproc(1);
    for k in 0 to 1 loop
      null;
    end loop;
    x := k;
  end procedure;

  -- Called, but this branch never runs
  function branch(a : integer) return integer is
  begin
    if a > 5 then
      return nobranch;
    end if;
    return a;
  end function;
  constant c_branch : integer := branch(1);
begin
  g_false : if false generate
    signal x : nosignaltype;
  begin
    i <= noname;
    -- numeric_std has no use clause in this unit
    i <= to_integer(v);
    i <= work.p.c + work.p.private;
    u_child : entity work.nochild;
    u_comp : nocomp;
    p_sens : process (nosens)
    begin
    end process;
    p_wait : process
    begin
      wait on nowait;
      wait for 5 nounit;
    end process;
    -- The package itself is not visible, only what it declares
    j <= p.c;
  end generate;
end architecture;
