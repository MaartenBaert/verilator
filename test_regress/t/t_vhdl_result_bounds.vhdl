-- DESCRIPTION: Verilator: the index range of the value of an operator, a function or a name
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The index range of a value follows from what gives it: the source of a standard function, the
-- standard for a predefined operator, and the object for a name.
package bounds_pkg is
  type flags is array (natural range <>) of boolean;
  type pair is record
    number : bit_vector(6 downto 3);
    flag : boolean;
  end record;
end package;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use ieee.numeric_std_unsigned.minimum;
use ieee.numeric_std_unsigned.maximum;
use work.bounds_pkg.all;

entity t is
end entity;

architecture test of t is
  signal down : std_logic_vector(9 downto 6) := "1100";
  signal up : std_logic_vector(2 to 5) := "1010";
  signal wide : std_logic_vector(0 to 5) := "001011";
  signal u : unsigned(9 downto 6) := "1100";
  signal s : signed(2 to 5) := "1010";
  signal b : bit_vector(9 downto 6) := "1100";
  signal f : flags(2 to 5) := (true, false, true, false);
  signal i : integer range 0 to 15 := 7;

  function text(left, right : integer; ascending : boolean) return string is
  begin
    if ascending then
      return integer'image(left) & " to " & integer'image(right);
    end if;
    return integer'image(left) & " downto " & integer'image(right);
  end function;

  procedure check(x : std_logic_vector; range_text : string; value : std_logic_vector) is
  begin
    assert text(x'left, x'right, x'ascending) = range_text and x = value
      report "std_logic_vector(" & text(x'left, x'right, x'ascending) & ") for " & range_text severity failure;
  end procedure;
  procedure check(x : unsigned; range_text : string; value : unsigned) is
  begin
    assert text(x'left, x'right, x'ascending) = range_text and x = value
      report "unsigned(" & text(x'left, x'right, x'ascending) & ") for " & range_text severity failure;
  end procedure;
  procedure check(x : signed; range_text : string; value : signed) is
  begin
    assert text(x'left, x'right, x'ascending) = range_text and x = value
      report "signed(" & text(x'left, x'right, x'ascending) & ") for " & range_text severity failure;
  end procedure;
  procedure check(x : bit_vector; range_text : string; value : bit_vector) is
  begin
    assert text(x'left, x'right, x'ascending) = range_text and x = value
      report "bit_vector(" & text(x'left, x'right, x'ascending) & ") for " & range_text severity failure;
  end procedure;
  procedure check(x : flags; range_text : string; value : flags) is
  begin
    assert text(x'left, x'right, x'ascending) = range_text and x = value
      report "flags(" & text(x'left, x'right, x'ascending) & ") for " & range_text severity failure;
  end procedure;

  -- The first and last element by their numbers, which only the right bounds give
  function ends(x : std_logic_vector) return std_logic_vector is
  begin
    return x(x'low) & x(x'high);
  end function;

  -- A recursive function lowers its own operands again
  function halves(x : std_logic_vector) return std_logic_vector is
    alias z : std_logic_vector(x'length - 1 downto 0) is x;
  begin
    if x'length = 1 then
      return x;
    end if;
    return halves(z(z'left downto x'length / 2)) & halves(z(x'length / 2 - 1 downto 0));
  end function;
  function depth(x : std_logic_vector) return integer is
  begin
    if x'length = 1 then
      return x'left;
    end if;
    return depth(x(x'left to x'right - 1) and x(x'left to x'right - 1)) + x'left;
  end function;

  function make(x : bit_vector(3 downto 0)) return pair is
  begin
    return (number => x, flag => x(3) = '1');
  end function;
begin
  process
  begin
    -- std_logic_1164: `1 to n`
    check(down and up, "1 to 4", "1000");
    check(up xor down, "1 to 4", "0110");
    check(not down, "1 to 4", "0011");
    check('1' and up, "1 to 4", "1010");
    check(up sll 1, "1 to 4", "0100");
    assert ends(down or up) = "10" severity failure;
    -- numeric_std: `n - 1 downto 0`
    check(u + 1, "3 downto 0", "1101");
    check(u * u, "7 downto 0", x"90");
    check(s - 1, "3 downto 0", "1001");
    check(resize(s, 6), "5 downto 0", "111010");
    check(shift_left(s, 1), "3 downto 0", "0100");
    check(-s, "3 downto 0", "0110");
    check(not u, "3 downto 0", "0011");
    check(maximum(u, "011111"), "5 downto 0", "011111");
    check(minimum(std_logic_vector'(down), wide), "5 downto 0", "001011");
    -- Predefined: those of the operand, and the index subtype for a concatenation
    check(b and "1010", "9 downto 6", "1000");
    check("1010" and b, "0 to 3", "1000");
    check(not b, "9 downto 6", "0011");
    check('0' nor b, "9 downto 6", "0011");
    check('1' nor b, "9 downto 6", "0000");  -- No short circuit: the array gives the length
    check('0' and b, "9 downto 6", "0000");
    check(b ror 1, "9 downto 6", "0110");
    check(b & '1', "0 to 4", "11001");
    check(f xor f, "2 to 5", (false, false, false, false));
    check(not f, "2 to 5", (false, true, false, true));
    -- Only the length of a slice is known here, as i is a signal
    assert (not b(i + 1 downto i)) = "01" and (b(i + 1 downto i) sll 1) = "00" severity failure;
    assert (b(i + 1 downto i) xor b(i downto i - 1)) = "10" severity failure;
    assert (not f(i - 4 to i - 2)) = (true, false, true) severity failure;
    -- Conversions, qualifications, parentheses and parts of names
    check(std_logic_vector(u), "9 downto 6", "1100");
    check(std_logic_vector(u + 1), "3 downto 0", "1101");
    check(unsigned(up), "2 to 5", "1010");
    check((down), "9 downto 6", "1100");
    check(std_logic_vector'(down and up), "1 to 4", "1000");
    check(down(8 downto 7), "8 downto 7", "10");
    check(to_bitvector(down), "3 downto 0", "1100");
    check(make("1001").number, "6 downto 3", "1001");
    -- Of the body that a call has
    check(halves(down) and halves(up), "1 to 4", "1000");
    assert depth(up) = 5 severity failure;
    std.textio.write(std.textio.output, "*-* All Finished *-*" & lf);
    std.env.finish;
    wait;
  end process;
end architecture;
