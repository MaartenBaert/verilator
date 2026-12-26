-- DESCRIPTION: Verilator: VHDL functions with null arguments, locals and results
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Recursion that ends at a null slice, and shifts written with a null slice at either end

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity t is end entity;
architecture a of t is
  signal k : integer := 0; signal v : std_logic_vector(7 downto 0) := x"96";
  signal s : std_logic_vector(7 downto 0) := x"00"; signal c : std_logic := '0';
  function pad(x : std_logic_vector; n : natural) return std_logic_vector is
    constant z : std_logic_vector(n - x'length - 1 downto 0) := (others => '0');
  begin
    if x'length = 0 then return ""; end if;
    return z & x;
  end;
  function rec(x : std_logic_vector) return natural is
    alias a : std_logic_vector(x'length - 1 downto 0) is x;
    constant m : natural := x'length / 2;
  begin
    if x'length = 0 then return 0; elsif x'length = 1 then if a(0) = '1' then return 1;
    else return 0; end if; end if;
    return rec(a(x'length - 1 downto m)) + rec(a(m - 1 downto 0));
  end;
  function par(x : std_logic_vector) return std_logic is begin
    if x'length = 0 then return '0'; end if;
    return x(x'left) xor par(x(x'left - 1 downto x'right));
  end;
  function strip(x : std_logic_vector; n : natural) return std_logic_vector is
    variable r : std_logic_vector(x'length - n - 1 downto 0);
  begin r := x(x'high - n downto x'low); return r; end;
  function maxi(x : integer_vector) return integer is variable m : integer := -1;
  begin for i in x'range loop if x(i) > m then m := x(i); end if; end loop; return m; end;
  constant none : integer_vector(1 to 0) := (others => 0);
  type names is array (natural range <>) of string(1 to 3);
  constant nn : names(0 to -1) := (others => "abc");
begin
  s <= v(7 downto 0) & v(-1 downto 0) when k = 0 else v(3 downto 0) & v(7 downto 4);
  process
    variable e : std_logic_vector(3 downto 0); variable sh : std_logic_vector(7 downto 0);
  begin
    wait for 1 ns;
    assert pad("101", 3) = "101" and pad("101", 5) = "00101"
      and pad(v(-1 downto 0), 4) = "" severity failure;
    assert rec(v) = 4 and rec("") = 0 and par(v) = '0'
      and par(v(4 downto 1)) = '1' severity failure;
    assert strip(v, 8) = "" and strip(v, 6) = "10" and maxi(none) = -1 and maxi((3, 9, 2)) = 9
      and nn'length = 0 severity failure;
    assert s = x"96" severity failure;
    for n in 0 to 8 loop
      sh := (n - 1 downto 0 => '0') & v(7 downto n);
      assert sh = std_logic_vector(shift_right(unsigned(v),
        n)) report integer'image(n) severity failure;
      sh := v(7 - n downto 0) & (n - 1 downto 0 => '0');
      assert sh = std_logic_vector(shift_left(unsigned(v),
        n)) report integer'image(n) severity failure;
      sh := (others => '1'); sh(n - 1 downto 0) := (others => '0');
      assert unsigned(sh) = 256 - 2 ** n severity failure;
    end loop;
    k <= 1; wait for 1 ns; assert s = x"69" severity failure;
    wait;
  end process;
end architecture;
