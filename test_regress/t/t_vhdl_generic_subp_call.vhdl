-- DESCRIPTION: Verilator: calls of generic subprograms
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package fns is
  function three(p, q, r : natural) return natural;
  function quiet(n : natural) return natural;
  function loud(n : natural) return natural;
end package;

package body fns is
  function three(p, q, r : natural) return natural is
  begin
    return p + 100 * q + 10000 * r;
  end function;
  function quiet(n : natural) return natural is
  begin
    return n * 2;
  end function;
  function loud(n : natural) return natural is
  begin
    report "loud " & integer'image(n);
    return n * 3;
  end function;
end package body;

package gb is
  generic (function f(n : natural) return natural);
  function g(n : natural) return natural;
end package;

package body gb is
  function g(n : natural) return natural is
    function inner(m : natural) return natural is
    begin
      return f(m) + 1;
    end function;
  begin
    return inner(n) + f(n + 1);
  end function;
end package body;

package gb_quiet is new work.gb generic map (f => work.fns.quiet);
package gb_loud is new work.gb generic map (f => work.fns.loud);

package offset is
  generic (n : natural);
  function f(a : natural) return natural;
end package;

package body offset is
  function f(a : natural) return natural is
  begin
    return a + n;
  end function;
end package body;

package offset1 is new work.offset generic map (1);
package offset2 is new work.offset generic map (2);

-- The defaults are those of the generic subprogram, whatever its actual has
entity e is
  generic (n : natural := 3;
           function f(a : natural; b : natural := n + 4; c : natural := 7) return natural;
           function z(a : natural := 9) return natural;
           function sqrt(k : real) return real);
  port (s : in natural; y1, y2, y3, y4 : out natural);
end entity;

architecture sim of e is
  constant root : natural := integer(sqrt(64.0));
begin
  y1 <= f(s);
  y2 <= f(s, c => 2);
  y3 <= f(c => 1, a => s);
  y4 <= z + 100 * z(1) + 10000 * root;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture sim of t is
  function two(p : natural := 1) return natural is
  begin
    return p * 5;
  end function;
  signal s : natural := 6;
  signal y1, y2, y3, y4 : natural;
  signal x : unsigned(15 downto 0) := x"6a5c";
begin
  i : entity work.e generic map (n => 5, f => work.fns.three, z => two, sqrt => ieee.math_real.log2)
    port map (s, y1, y2, y3, y4);

  -- The iterations share their declarations
  g : for k in 0 to 2 generate
    constant c : unsigned(3 downto 0) := to_unsigned(k * 2 + 1, 4);
    function wide(z : natural) return natural is
    begin
      return k + z;
    end function;
    signal a, b : unsigned(7 downto 0);
  begin
    a <= resize(x(to_integer(c) + k + 2 downto to_integer(c)), 8);
    b <= resize(x(wide(s) + 2 downto wide(s)), 8);
    process
    begin
      wait for 1 ns;
      assert a = (x srl (2 * k + 1)) mod 2 ** (k + 3) severity failure;
      assert b = (x srl (6 + k)) mod 8 severity failure;
      wait;
    end process;
  end generate;

  process
    variable v : natural;
  begin
    wait for 1 ns;
    assert y1 = 6 + 900 + 70000 severity failure;
    assert y2 = 6 + 900 + 20000 severity failure;
    assert y3 = 6 + 900 + 10000 severity failure;
    assert y4 = 45 + 500 + 60000 severity failure;
    v := work.gb_quiet.g(s);
    assert v = 27 severity failure;
    v := work.gb_loud.g(s);
    assert v = 40 severity failure;
    -- Functions of two instances are two functions
    assert work.offset2.f(s) - work.offset1.f(s) = 1 severity failure;
    wait for 1 ns;
    report "done";
    std.env.finish;
  end process;
end architecture;
