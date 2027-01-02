-- DESCRIPTION: Verilator: VHDL strings whose length depends on a value
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The expected output is that of GHDL, which puts another prefix in front of a message.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;

entity t is
end entity;

architecture sim of t is
  type state_t is (idle, run, 'x', stopped);
  type named_t is (a, bcd);
  subtype small_t is integer range -5 to 99;
  type ints_t is array (natural range <>) of integer;
  constant VALUES : ints_t := (0, -7, 5, 12, 2147483647, -2147483647);
  constant WORDS : string := "onethree";

  signal n : integer := 0;
  signal small : small_t := 0;
  signal flag : std_logic;
  signal digits : integer;

  function kind(v : integer) return string is
  begin
    if v < 0 then
      return "negative";
    elsif v = 0 then
      return "";
    end if;
    return "+" & integer'image(v);
  end function;

  -- The results have other bounds too
  function part(v : integer) return string is
  begin
    if v < 0 then
      return WORDS(1 to 3);
    end if;
    return WORDS(4 to 8);
  end function;

  function wrap(s : string) return string is
  begin
    return '<' & s & '>';
  end function;

  function twice(s : string) return string is
    constant ONCE : string := wrap(s);
    alias again : string is ONCE;
  begin
    return ONCE & "," & again;
  end function;

  function operands(rd, rs : integer; offset : integer) return string is
    constant P : string := "x";
  begin
    return P & integer'image(rd) & ", " & integer'image(offset) & "(" & P & integer'image(rs) & ")";
  end function;

  function count(s : string; c : character) return natural is
    variable found : natural := 0;
  begin
    for i in 1 to s'length loop
      if s(i) = c then
        found := found + 1;
      end if;
    end loop;
    return found;
  end function;

  function codes(s : string) return string is
  begin
    return integer'image(character'pos(s(1))) & " " & integer'image(character'pos(s(2))) & " "
      & integer'image(character'pos(s(3)));
  end function;

  procedure show(name, s : string) is
    variable l : line;
  begin
    report name & ": [" & s & "] " & integer'image(s'length) & " " & integer'image(s'low)
      & " " & integer'image(s'high);
    write(l, name & ' ' & s & '|');
    write(l, s, left, 12);
    write(l, '|');
    write(l, s, right, 12);
    write(l, string'("|"));
    write(l, s);
    writeline(output, l);
  end procedure;

  procedure compare(s, t : string) is
  begin
    report boolean'image(s = t) & " " & boolean'image(s < t) & " " & boolean'image(s >= t) & " "
      & boolean'image(s & t = t & s) & " " & boolean'image(s = "12") & " "
      & boolean'image("5" & NUL = s) & " " & boolean'image(s = "");
  end procedure;
begin
  -- Without a process there are no statements that could hold a part of the text
  flag <= '1' when integer'image(small) = "-5" or "1" & integer'image(small) = "112" else '0';
  digits <= count(integer'image(n), '7');

  process
    variable state : state_t := idle;
    variable l : line;
    variable buf : string(1 to 12);
  begin
    for i in VALUES'range loop
      n <= VALUES(i);
      small <= VALUES(i) mod 100 - 5 * (i mod 2);
      state := state_t'val(i mod 4);
      wait for 1 ns;

      show("image", integer'image(n));
      show("range", small_t'image(small));
      show("outside", small_t'image(n) & " " & positive'image(-n / 2) & " " & to_string(small));
      show("codes", codes(character'image(character'val(200 + i))));
      show("state", state_t'image(state));
      show("fixed", named_t'image(a) & std_logic'image(flag));
      show("bool", boolean'image(n > 0));
      show("time", time'image(now));
      show("real", to_string(real(n), 2));
      show("to_string", to_string(n) & to_string(n > 0));
      show("kind", kind(n));
      show("part", wrap(part(n)));
      show("twice", twice(kind(n)));
      show("operands", operands(i * 9, n mod 32, n));
      show("nested", wrap(wrap(kind(n)) & kind(n / 2) & "; " & twice(state_t'image(state))));
      report "digits " & integer'image(digits) & " flag " & std_logic'image(flag);
      report integer'image(count(operands(1, n, 1), '1'));

      compare(integer'image(n), kind(n));
      compare(integer'image(n), integer'image(small));
      compare(part(n), "one");

      if kind(n)'length = 2 then
        case kind(n) is
          when "+5" => report "five";
          when others => report "no five";
        end case;
      end if;
      if kind(n)'length > 2 then
        report kind(n)(2 to 3) & kind(n)(kind(n)'length);
      end if;

      -- Text in the front of a buffer
      buf := (others => '.');
      buf(1 to integer'image(n)'length) := integer'image(n);
      report buf;
    end loop;
    std.env.finish;
    wait;
  end process;
end architecture;
