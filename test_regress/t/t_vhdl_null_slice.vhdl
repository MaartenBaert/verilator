-- DESCRIPTION: Verilator: VHDL null slices in expressions, actuals and assignments
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A slice whose range is null has no elements (IEEE 1076-2008 8.5)

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity t is end entity;
architecture a of t is
  signal v, w : std_logic_vector(7 downto 0) := x"a5";
  signal y : std_logic_vector(7 downto 0);
  signal i : integer;
  function len(x : std_logic_vector) return integer is begin return x'length; end;
  function rev(x : std_logic_vector) return std_logic_vector is
    variable r : std_logic_vector(x'length - 1 downto 0);
    alias z : std_logic_vector(x'length - 1 downto 0) is x;
  begin
    for k in r'range loop r(k) := z(z'length - 1 - k); end loop;
    return r;
  end;
  function orr(x : std_logic_vector) return std_logic is
    variable r : std_logic := '0';
  begin
    for k in x'range loop r := r or x(k); end loop;
    return r;
  end;
begin
  y <= w(7 downto 0) & w(-1 downto 0);
  i <= len(v(-1 downto 0));
  process
    variable a : bit_vector(-1 downto 0) := (others => '0');
    variable b : std_logic_vector(7 downto 0);
    variable s : unsigned(7 downto 0);
  begin
    wait for 1 ns;
    assert y = x"a5" severity failure;
    assert i = 0 severity failure;
    assert a'length = 0 severity failure;
    for k in 0 to 8 loop
      assert v(k - 1 downto 0) = w(k - 1 downto 0) severity failure;
      b := v(7 downto k) & v(k - 1 downto 0);
      assert b = x"a5" report "k" severity failure;
      b := rev(v(k - 1 downto 0)) & rev(v(7 downto k));
      assert orr(v(k - 1 downto 0)) = '1' or k = 0 severity failure;
      assert orr(v(k - 1 downto 0)) = '0' or k > 0 severity failure;
      assert len(v(k - 1 downto 0)) = k severity failure;
      b := (others => '0');
      b(k - 1 downto 0) := v(k - 1 downto 0);
    end loop;
    assert b = x"a5" severity failure;
    assert (v(-1 downto 0) = v(3 downto 4)) severity failure;
    assert not (v(-1 downto 0) = v(3 downto 3)) severity failure;
    assert v(-1 downto 0) < v(3 downto 3) severity failure;
    assert not (v(-1 downto 0) /= "") severity failure;
    s := resize(unsigned(v(-1 downto 0)), 8);
    assert s = 0 severity failure;
    wait;
  end process;
end architecture;
