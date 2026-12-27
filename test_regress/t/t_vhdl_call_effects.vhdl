-- DESCRIPTION: Verilator: operands with effects run once, from left to right
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- `forms` has expressions with several calls that change a variable, `steps` the same with one
-- call in each statement. They run with known actuals, in a process, in a concurrent statement
-- and as a procedure. VHDL leaves the order of operands open: GHDL evaluates the actuals of a function
-- from right to left in form 8.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture test of t is
  constant count : natural := 13;
  type ints is array (0 to 7) of integer;

  function add(a, b : integer; c : integer := 7) return integer is
  begin
    return 2 * a - b + 3 * c;
  end function;

  -- The value of form `form`, starting from `k`. `whole` selects the expressions.
  procedure run(form, k : in natural; whole : in boolean; result : out integer) is
    variable n : natural := k;
    variable r : integer := 0;
    variable b, b1 : boolean := false;
    variable i1, i2, i3 : integer;
    variable v : ints := (3, 1, 4, 1, 5, 9, 2, 6);
    variable u : unsigned(7 downto 0) := x"5a";
    variable u1, u2 : unsigned(7 downto 0);
    variable s : std_logic;

    impure function nx return natural is
    begin
      n := (n * 5 + 3) mod 64;
      return n;
    end function;

    impure function nb return boolean is
    begin
      return nx mod 4 >= 2;
    end function;

    impure function nt return std_logic is
    begin
      if nx mod 4 >= 2 then
        return '1';
      end if;
      return '0';
    end function;

    impure function nv return unsigned is
    begin
      return to_unsigned(nx * 3, 8);
    end function;

    procedure bump(a : inout integer; q : in integer) is
    begin
      a := a + 2 * q;
      n := (n + 1) mod 64;
    end procedure;
  begin
    if whole then
      case form is
        when 0 => b := nb and nb;
        when 1 => b := nb or nb;
        when 2 => b := not (nb and nb) and nb;
        when 3 => b := (n > 20 and v(nx mod 8) > 3) = nb;
        when 4 => r := boolean'pos(nb and (nb or nb)) * 4 + boolean'pos(nb);
        when 5 => r := n - nx * n + nx - n;
        when 6 => r := v(nx mod 8) - 7 * v(nx mod 8);
        when 7 => v(n mod 8) := nx;
        when 8 => r := add(n, nx, add(nx, n));
        when 9 => bump(v(nx mod 8), nx);
        when 10 => u := resize(nv, 8) - nv;
        when 11 => u := (0 to 1 => nt, 2 to 7 => '1') + nv;
        when others => v := (nx, n, nx, others => nx);
      end case;
    else
      case form is
        when 0 =>
          b := nb;
          if b then
            b := nb;
          end if;
        when 1 =>
          b := nb;
          if not b then
            b := nb;
          end if;
        when 2 =>
          b := nb;
          if b then
            b := nb;
          end if;
          b := not b;
          if b then
            b := nb;
          end if;
        when 3 =>
          b := n > 20;
          if b then
            i1 := nx;
            b := v(i1 mod 8) > 3;
          end if;
          b1 := nb;
          b := b = b1;
        when 4 =>
          b := nb;
          if b then
            b := nb;
            if not b then
              b := nb;
            end if;
          end if;
          b1 := nb;
          r := boolean'pos(b) * 4 + boolean'pos(b1);
          b := false;
        when 5 =>
          i1 := n;
          i2 := nx;
          i3 := n;
          r := i1 - i2 * i3;
          i1 := nx;
          r := r + i1 - n;
        when 6 =>
          i1 := nx;
          i2 := nx;
          r := v(i1 mod 8) - 7 * v(i2 mod 8);
        when 7 =>
          i1 := n;
          i2 := nx;
          v(i1 mod 8) := i2;
        when 8 =>
          i1 := n;
          i2 := nx;
          i3 := nx;
          r := add(i1, i2, add(i3, n));
        when 9 =>
          i1 := nx mod 8;
          i2 := nx;
          bump(v(i1), i2);
        when 10 =>
          u1 := nv;
          u2 := nv;
          u := u1 - u2;
        when 11 =>
          u1 := x"3f";
          s := nt;
          u1(7) := s;
          s := nt;
          u1(6) := s;
          u2 := nv;
          u := u1 + u2;
        when others =>
          i1 := nx;
          v(0) := i1;
          v(1) := n;
          for i in 2 to 7 loop
            i1 := nx;
            v(i) := i1;
          end loop;
      end case;
    end if;
    for i in v'range loop
      r := (r * 3 + v(i)) mod 4096;
    end loop;
    r := (r + to_integer(u)) mod 4096;
    result := (r * 2 + boolean'pos(b)) * 64 + n;
  end procedure;

  impure function forms(form, k : natural) return integer is
    variable r : integer;
  begin
    run(form, k, true, r);
    return r;
  end function;

  impure function steps(form, k : natural) return integer is
    variable r : integer;
  begin
    run(form, k, false, r);
    return r;
  end function;

  signal k : natural range 0 to 63 := 0;
  type results is array (0 to count - 1) of integer;
  signal form_results, step_results : results;
begin
  concurrent : for f in 0 to count - 1 generate
    form_results(f) <= forms(f, k);
    step_results(f) <= steps(f, k);
    known : if true generate
      constant c0 : integer := forms(f, 6);
      constant c1 : integer := forms(f, 39);
      signal dummy : std_logic;
    begin
      assert c0 = steps(f, 6) and c1 = steps(f, 39)
        report "evaluated form " & integer'image(f) severity failure;
      dummy <= '0';
    end generate;
  end generate;

  process
    variable a, b : integer;
  begin
    for i in 0 to 63 loop
      k <= i;
      wait for 1 ns;
      for f in 0 to count - 1 loop
        run(f, k, true, a);
        run(f, k, false, b);
        assert a = b report "procedure, form " & integer'image(f) severity failure;
        assert forms(f, k) = b report "function, form " & integer'image(f) severity failure;
        assert form_results(f) = b and step_results(f) = b
          report "concurrent form " & integer'image(f) severity failure;
      end loop;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
