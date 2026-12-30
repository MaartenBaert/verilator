-- DESCRIPTION: Verilator: VHDL maximum and minimum with a null array
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- numeric_std gives a null array for a null operand. Of other arrays, a null one is the smallest.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture a of t is
  constant nu : unsigned(0 downto 1) := (others => '0');
  constant nsg : signed(0 downto 1) := (others => '0');
  constant nv : std_logic_vector(0 downto 1) := (others => '0');
  constant ni : integer_vector(1 to 0) := (others => 0);
  signal x : std_logic_vector(3 downto 0) := "1010";
  signal n : integer := 7;

  function len(v : unsigned) return integer is begin return v'length; end function;
  function len(v : signed) return integer is begin return v'length; end function;
  function len(v : std_logic_vector) return integer is begin return v'length; end function;
  function len(v : integer_vector) return integer is begin return v'length; end function;
begin
  process
  begin
    wait for 1 ns;
    assert len(maximum(nu, unsigned(x))) = 0 and len(minimum(unsigned(x), nu)) = 0
      severity failure;
    assert len(maximum(signed(x), nsg)) = 0 and len(minimum(nsg, signed(x))) = 0
      severity failure;
    assert len(maximum(nu, 3)) = 0 and len(minimum(3, nu)) = 0 severity failure;
    assert len(maximum(nv, x)) = 4 and len(minimum(x, nv)) = 0 severity failure;
    assert maximum(x, nv) = "1010" severity failure;
    assert len(maximum(ni, integer_vector'(1, n))) = 2 severity failure;
    assert len(minimum(integer_vector'(1, n), ni)) = 0 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
