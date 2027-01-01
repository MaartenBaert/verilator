-- DESCRIPTION: Verilator: functions of the standard packages by their declaration, not their name
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package checks is
  procedure check(ok : boolean; name : string);
end package;

package body checks is
  procedure check(ok : boolean; name : string) is
  begin
    assert ok report "Wrong: " & name severity failure;
  end procedure;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.std_logic_signed.all;
use work.checks.all;

entity older is
end entity;

architecture test of older is
  signal a : std_logic_vector(3 downto 0) := "1100";
  signal n : std_logic_vector(1 downto 0) := "11";
  signal one : std_logic := '1';
  signal s : ieee.std_logic_arith.signed(3 downto 0) := "1100";
  signal u : ieee.std_logic_arith.unsigned(3 downto 0) := "1100";
begin
  process
  begin
    wait for 1 ns;
    check(conv_integer(a) = -4, "conv_integer of std_logic_signed");
    check(ieee.std_logic_unsigned.conv_integer(a) = 12, "conv_integer of std_logic_unsigned");
    check(shr(a, n) = "1111", "shr of std_logic_signed, whose count is unsigned");
    check(ieee.std_logic_unsigned.shr(a, n) = "0001", "shr of std_logic_unsigned");
    check(std_logic_vector(ieee.std_logic_arith.shr(s, ieee.std_logic_arith.unsigned'("01"))) = "1110",
          "shr of signed");
    check(std_logic_vector(ieee.std_logic_arith.shr(u, ieee.std_logic_arith.unsigned'("01"))) = "0110",
          "shr of unsigned");
    check(a + one = "1101" and one + a = "1101" and a - one = "1011", "std_logic beside std_logic_signed");
    check(n = a + 3 and n > a and a < 0, "comparison of std_logic_signed");
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std_unsigned.all;
use work.checks.all;

entity vectors is
end entity;

architecture test of vectors is
  signal a : std_logic_vector(3 downto 0) := "1101";
  signal b : bit_vector(3 downto 0) := "0110";
  signal c : bit_vector(1 downto 0) := "10";
  signal one : std_logic := '1';
  signal size : std_logic_vector(8 downto 3);
  constant five : std_logic_vector(3 downto 0) := "0101";
begin
  process
  begin
    wait for 1 ns;
    check((a sra 1) = "0110" and (a sla 1) = "1010", "shift of numeric_std_unsigned");
    check(ieee.std_logic_1164."srl"(a, 1) = "0110", "shift of std_logic_1164");
    check((b sla 1) = bit_vector'("1100") and (not b sla 1) = bit_vector'("0011"), "predefined shift");
    check((not b sra 1) = bit_vector'("1100"), "predefined shift to the right");
    check(a + one = 14 and a - one = 12, "std_logic beside numeric_std_unsigned");
    -- The size is an array, although its value is known here
    check(resize(a, five) = "1101", "resize to a constant array");
    check(resize(a, size) = "001101", "resize to a signal");
    check(to_slv(5, size) = "000101" and to_slv(5, five) = "0101", "to_slv to an array");
    check(to_bitvector(a, '0') = bit_vector'("1101"), "the value of a metavalue");
    check(ieee.numeric_bit_unsigned."<"(c, b), "numeric_bit_unsigned compares numbers");
    check(c > b, "bit_vector compares elements");
    check(ieee.numeric_bit_unsigned."?<"(c, b) = '1', "matching operator of numeric_bit_unsigned");
    check(ieee.numeric_bit_unsigned."?="(6, c) = '0', "integer that does not fit");
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.checks.all;

entity t is
end entity;

architecture test of t is
  signal u2 : unsigned(1 downto 0) := "10";
  signal u4 : unsigned(3 downto 0) := "0010";
  signal s2 : signed(1 downto 0) := "10";
  signal s4 : signed(3 downto 0) := "1110";
  signal n : natural := 1;
  constant five : unsigned(3 downto 0) := "0101";
begin
  older_i : entity work.older;
  vectors_i : entity work.vectors;

  process
  begin
    wait for 1 ns;
    check(resize(u2, five) = "0010" and resize(s2, signed(five)) = "1110", "resize to a constant array");
    check(to_unsigned(n, five) = "0001" and to_signed(-n, signed(five)) = "1111", "conversion to a constant array");
    -- A matching operator extends the shorter number, std_match does not
    check((u2 ?= u4) = '1' and (s2 ?= s4) = '1' and (u2 ?/= u4) = '0', "matching operators");
    check((s2 ?= "0010") = '0' and (s2 ?= "--10") = '1' and ("-" ?= s4(0 downto 0)) = '1', "matching a literal");
    check((s4 ?= "-0") = '1' and (u4 ?= "-1") = '0', "extended don't-care");
    check(not std_match(u2, u4) and not std_match(s2, s4), "std_match of different lengths");
    check(std_match(u4, "00--") and not std_match("1---", u4), "std_match");
    check(shift_right(s4, n) = "1111", "shift_right");
    wait for 1 ns;
    std.textio.write(std.textio.output, "*-* All Finished *-*" & LF);
    std.env.finish;
  end process;
end architecture;
