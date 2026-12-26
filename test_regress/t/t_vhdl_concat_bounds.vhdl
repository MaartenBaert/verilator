-- DESCRIPTION: Verilator: VHDL bounds of a concatenation
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The result of "&" starts at the left bound of the index subtype, in its direction
-- (IEEE 1076-2008 9.2.5)

library ieee; use ieee.std_logic_1164.all;
entity t is end entity;
architecture a of t is
  type r1 is range 0 to 7; type r2 is range 7 downto 0;
  type t1 is array (r1 range <>) of bit; type t2 is array (r2 range <>) of bit;
  type ia is array (natural range <>) of integer; type ib is array (integer range <>) of integer;
  type ba is array (positive range <>) of std_logic_vector(1 downto 0);
  constant c : std_logic_vector := "10" & "00";
  constant k : t1(0 to 7) := "11001010"; constant l : t2(7 downto 0) := "11001010";
  constant k2 : t1 := k(1 to 3) & k(3 to 4); constant l2 : t2 := l(3 downto 1) & l(4 downto 3);
  signal i4 : ia(4 to 5) := (4, 5); signal i9 : ia(9 downto 8) := (9, 8);
  signal v : std_logic_vector(7 downto 4) := "1010";
  signal b3 : ba(3 to 4) := ("01", "10"); signal e : std_logic_vector(-1 downto 0);
  function lft(x : std_logic_vector) return integer is begin return x'left; end;
  function fst(x : std_logic_vector) return std_logic is begin return x(0); end;
  function lfi(x : ia) return integer is begin return 100 * x'left + 10 * x'right + x(1); end;
  function lfb(x : ba) return integer is begin return x'left; end;
  function g1(x : t1) return r1 is begin return x'right; end;
  function g2(x : t2) return r2 is begin return x'left; end;
  function dg(x : std_logic_vector) return integer is constant y : std_logic_vector := x & '1';
  begin if y(0) = '1' and y'ascending then return y'right; end if; return -1; end;
begin
  process begin
    assert c(0) = '1' and c'left = 0 and c'right = 3 and c'ascending severity failure;
    assert k2'left = 0 and k2'right = 4 and k2(0) = '1' report "k2" severity failure;
    assert l2'left = 7 and l2'right = 3 and not l2'ascending report "l2" severity failure;
    assert lft(v & '0') = 0 and fst(v & '0') = '1' and lft(v & e) = 0
      and lft('1' & e) = 0 report "v" severity failure;
    assert lfi(i4 & i9) = 35 report integer'image(lfi(i4 & i9)) severity failure;
    assert lfi(i9 & 7) = 28 report integer'image(lfi(i9 & 7)) severity failure;
    assert lfb(b3 & b3) = 1 and lfb("11" & b3) = 1 report "ba" severity failure;
    assert g1(k(1 to 2) & k(1 to 1)) = 2
      and g2(l(2 downto 2) & '1') = 7 report "g" severity failure;
    assert dg(v) = 4 report "dg" severity failure;
    wait;
  end process;
end architecture;
