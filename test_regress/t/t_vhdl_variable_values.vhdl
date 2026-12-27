-- DESCRIPTION: Verilator: what is known about the values of variables, which gives slices their width
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;

entity t is end entity;

architecture rtl of t is
  subtype v4_t is std_logic_vector(3 downto 0);
  subtype v32_t is std_logic_vector(31 downto 0);
  type rec_t is record o, p : integer; end record;
  type arr_t is array (0 to 1) of integer;

  -- The reference: v(p + 3 downto p), bit by bit
  function bits(v : v32_t; p : integer) return v4_t is
    variable r : v4_t;
  begin
    for i in 0 to 3 loop r(i) := v(p + i); end loop;
    return r;
  end function;

  -- The same writes in an inlined function
  function func(v : v32_t; s : integer; c : std_logic) return std_logic_vector is
    variable p, q : integer := s;
    variable j : integer := p + 3;
    variable a : arr_t := (s, s);
    variable r : rec_t := (s, s);
    alias pa : integer is p;
    alias a1 : integer is a(1);
    variable o : std_logic_vector(23 downto 0);
  begin
    q := p; pa := p + 2;
    o(3 downto 0) := v(q + 3 downto q) xor bits(v, s);
    o(7 downto 4) := v(p + 3 downto p) xor bits(v, s + 2);
    j := r.p + 3;
    o(11 downto 8) := v(j downto r.p) xor bits(v, s);
    if c = '1' then a1 := a(0) + 1; r.p := 7; end if;
    o(15 downto 12) := v(a(1) + 3 downto a1) xor bits(v, a(1));
    o(19 downto 16) := v(r.p + 3 downto r.p) xor bits(v, r.p);
    o(23 downto 20) := v(j downto j - 3) xor bits(v, s);
    return o;
  end function;

  signal clk : std_logic := '0';
  signal x : v32_t := x"00000000";
begin
  clk <= not clk after 5 ns when now < 400 ns;

  process
    variable v : v32_t := x"9D2C5680";
    variable p, q, j : integer := 0;
    variable a : arr_t := (0, 0);
    variable r : rec_t := (0, 0);
    variable s : v32_t;
    variable l : line;
    alias pa : integer is p;

    procedure set(o : out integer; i : in integer) is begin o := i; end procedure;
    procedure step is begin p := (p + 3) mod 8; end procedure;
    procedure step_if(c : std_logic) is
    begin
      if c = '0' then return; end if;
      step;
    end procedure;
    impure function next_p return integer is
    begin
      step;
      return p;
    end function;
    procedure check(got : v4_t; at : integer; what : string) is
    begin
      assert got = bits(v, at) report what severity failure;
    end procedure;
  begin
    for n in 0 to 31 loop
      v := v(18 downto 0) & v(31 downto 19);
      v := v xor std_logic_vector(to_unsigned(n * 73, 32));
      p := n mod 8;
      -- A value that is kept while its source changes, by each way to write it
      q := p; p := (p + 1) mod 8;
      check(v(q + 3 downto q), q, "whole");
      check(v(p + 3 downto p), p, "whole, new");
      q := p; j := p + 3; pa := (pa + 3) mod 8;
      check(v(j downto q), q, "alias");
      check(v(p + 3 downto pa), p, "alias, new");
      q := p; set(p, (q + 3) mod 8);
      check(v(q + 3 downto q), q, "out");
      check(v(p + 3 downto p), p, "out, new");
      q := p; step;
      check(v(q + 3 downto q), q, "outer variable");
      q := p; step_if(v(9));
      check(v(q + 3 downto q), q, "outer variable, return");
      q := p; j := next_p;
      check(v(q + 3 downto q), q, "impure");
      check(v(j + 3 downto j), p, "impure, result");
      -- Parts of an object
      r.p := p; a(1) := q; j := r.p + 3;
      check(v(j downto r.p), p, "field");
      set(r.p, q);
      check(v(j downto j - 3), p, "out field");
      check(v(r.p + 3 downto r.p), q, "out field, new");
      j := a(1) + 3; a := (q, p);
      check(v(j downto j - 3), q, "array");
      for i in a'range loop a(i) := (a(i) + 1) mod 8; end loop;
      check(v(a(1) + 3 downto a(1)), (p + 1) mod 8, "element in loop");
      write(l, string'("5")); q := p; read(l, p);
      check(v(p + 3 downto p), 5, "read, new"); check(v(q + 3 downto q), q, "read");
      -- Branches: the value from before does not hold after them, nor in the other one
      q := p;
      if v(9) = '1' then p := (p + 3) mod 8; check(v(p + 3 downto p), p, "then");
      elsif p > 3 then check(v(p + 3 downto q), q, "elsif"); q := 1;
      else p := 2; end if;
      check(v(p + 3 downto p), p, "after if");
      check(v(q + 3 downto q), q, "after if, other");
      case v(11 downto 10) is
        when "00" => q := p; p := 5;
        when "01" => check(v(p + 3 downto p), p, "choice");
        when others => step;
      end case;
      check(v(q + 3 downto q), q, "after case");
      check(v(p + 3 downto p), p, "after case, other");
      -- Loops: what an iteration writes, the next one reads
      for i in 0 to 3 loop
        check(v(q + 3 downto q), q, "loop");
        q := p;
        exit when v(12 + i) = '1';
        next when v(20 + i) = '1';
        p := (p + i) mod 8;
        check(v(p + 3 downto p), p, "loop, new");
      end loop;
      check(v(q + 3 downto q), q, "after loop");
      check(v(p + 3 downto p), p, "after loop, other");
      j := 0;
      while j < p loop
        check(v(q + 3 downto q), q, "while");
        q := (q + 1) mod 8; j := j + 2;
      end loop;
      -- A slice as target
      s := (others => '0'); s(p + 3 downto p) := v(q + 3 downto q);
      for i in 0 to 31 loop
        if i >= p and i < p + 4 then
          assert s(i) = v(q + i - p) report "target" severity failure;
        else
          assert s(i) = '0' report "beside target" severity failure;
        end if;
      end loop;
      assert func(v, p, v(9)) = x"000000" report "function" severity failure;
      -- A wait
      q := p; x <= v;
      wait until rising_edge(clk);
      check(x(q + 3 downto p), p, "wait");
    end loop;
    write(output, "*-* All Finished *-*" & LF);
    std.env.finish;
  end process;
end architecture;
