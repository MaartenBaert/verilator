-- DESCRIPTION: Verilator: functions that read a file give memories their values
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use ieee.std_logic_textio.all;
use std.textio.all;

package p is
  type mem_t is array (0 to 3) of std_logic_vector(7 downto 0);
  impure function by_range(name : string) return mem_t;
  constant rom : mem_t;
end package;

package body p is
  impure function by_range(name : string) return mem_t is
    file f : text open read_mode is name;
    variable l : line;
    variable r : mem_t;
  begin
    for i in mem_t'range loop
      readline(f, l);
      hread(l, r(i));
    end loop;
    return r;
  end function;

  constant rom : mem_t := by_range("t_hex.txt");
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;
use work.p.all;

entity t is
  generic (dir : string := "");
end entity;

architecture test of t is
  constant name_c : string := "t_hex";

  -- As many lines as there are, with blank ones and comments
  impure function by_while(name : string) return mem_t is
    file f : text open read_mode is name;
    variable l : line;
    variable r : mem_t := (others => x"ee");
    variable i : natural := 0;
  begin
    while not endfile(f) loop
      readline(f, l);
      next when l'length = 0;
      if l(1) /= '#' then
        hread(l, r(i));
        i := i + 1;
      end if;
    end loop;
    return r;
  end function;

  impure function by_bits(name : string) return mem_t is
    file f : text open read_mode is name;
    variable l : line;
    variable b : bit_vector(7 downto 0);
    variable good : boolean;
    variable r : mem_t := (others => x"dd");
  begin
    for i in mem_t'range loop
      exit when endfile(f);
      readline(f, l);
      read(l, b, good);
      if good then
        r(i) := to_stdlogicvector(b);
      end if;
    end loop;
    return r;
  end function;

  -- Nested loops over the characters, and calls of other subprograms
  impure function by_characters(name : string) return mem_t is
    function digit(c : character) return std_logic_vector is
    begin
      case c is
        when '0' to '9' =>
          return std_logic_vector(to_unsigned(character'pos(c) - character'pos('0'), 4));
        when 'A' to 'F' =>
          return std_logic_vector(to_unsigned(character'pos(c) - character'pos('A') + 10, 4));
        when others => return "0000";
      end case;
    end function;
    procedure word(file f : text; w : out std_logic_vector) is
      variable l : line;
      variable s : string(1 to 2);
    begin
      readline(f, l);
      read(l, s);
      w := digit(s(1)) & digit(s(2));
    end procedure;
    file f : text open read_mode is name;
    variable r : mem_t;
  begin
    for i in mem_t'range loop
      word(f, r(i));
    end loop;
    return r;
  end function;

  -- Without a file there is a default
  impure function optional(name : string) return mem_t is
    file f : text;
    variable status : file_open_status;
    variable l : line;
    variable r : mem_t := (others => x"cc");
  begin
    if name = "" then
      return r;
    end if;
    file_open(status, f, name, read_mode);
    if status = open_ok then
      readline(f, l);
      oread(l, r(0));
      file_close(f);
    end if;
    return r;
  end function;

  signal ranged : mem_t := by_range(dir & name_c & ".txt");
  signal whiled : mem_t := by_while("t_comments.txt");
  signal bits : mem_t := by_bits("t_bits.txt");
  signal none : mem_t := optional("");
  signal missing : mem_t := optional("t_missing.txt");
  signal octal : mem_t := optional("t_octal.txt");
  shared variable characters : mem_t := by_characters("t_hex.txt");
  constant constant_c : mem_t := by_range("t_hex.txt");
  signal copied : mem_t := rom;
  signal clk : std_logic := '0';
  signal address : unsigned(1 downto 0) := "01";
  signal from_rom, from_constant, from_signal : std_logic_vector(7 downto 0);

  procedure check(what : string; value, expected : mem_t) is
  begin
    for i in mem_t'range loop
      assert value(i) = expected(i)
        report what & " " & integer'image(i) & ": " & to_hstring(value(i))
        severity failure;
    end loop;
  end procedure;
begin
  clk <= '1' after 2 ns;
  from_rom <= rom(to_integer(address));
  from_constant <= constant_c(to_integer(address));
  from_signal <= ranged(to_integer(address));

  process (clk)
  begin
    if rising_edge(clk) then
      ranged(1) <= ranged(3);
    end if;
  end process;

  process
    constant hex_c : mem_t := (x"1A", x"2B", x"3C", x"4D");
    variable local : mem_t := by_while("t_comments.txt");
  begin
    wait for 1 ns;
    check("ranged", ranged, hex_c);
    check("whiled", whiled, (x"51", x"62", x"ee", x"ee"));
    check("local", local, (x"51", x"62", x"ee", x"ee"));
    check("bits", bits, (x"81", x"dd", x"7e", x"dd"));
    check("none", none, (others => x"cc"));
    check("missing", missing, (others => x"cc"));
    check("octal", octal, (0 => x"ff", others => x"cc"));
    -- The third line begins with blanks, which are characters here
    check("characters", characters, (x"1A", x"2B", x"00", x"4D"));
    check("constant", constant_c, hex_c);
    check("rom", rom, hex_c);
    check("copied", copied, hex_c);
    assert from_rom = x"2B" and from_constant = x"2B" and from_signal = x"2B" severity failure;
    local := by_range("t_hex.txt");
    check("again", local, hex_c);
    wait for 2 ns;
    check("written", ranged, (x"1A", x"4D", x"3C", x"4D"));
    wait;
  end process;
end architecture;
