-- DESCRIPTION: Verilator: VHDL comparison with 'Z'
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Synthesized logic has no 'Z' to compare with, so nothing equals one. Only what elaboration knows
-- is compared as written. A simulator gives other values, so this has a warning for each place.

library ieee;
use ieee.std_logic_1164.all;

entity pad is
  port (io : inout std_logic; free : out bit);
end entity;

architecture rtl of pad is
begin
  io <= 'Z';
  free <= '1' when io = 'Z' else '0';
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture test of t is
  constant HIZ : std_logic := 'Z';
  constant TBL : std_logic_vector(1 downto 0) := "0Z";
  type rec_t is record
    a : std_logic;
    r : real;
  end record;
  signal en : std_logic := '0';
  signal s : std_logic;
  signal v : std_logic_vector(1 downto 0) := "00";
  signal u : unsigned(1 downto 0) := "00";
  signal r : rec_t := ('0', 0.0);
  signal i : integer range 0 to 1 := 0;
  signal eq : bit_vector(0 to 22);
  signal ne : bit_vector(0 to 6);
  signal c1, c2, c3, c4, c5, c6, c7, c8 : integer;
  signal free : bit;

  function to_b(x : boolean) return bit is
  begin
    if x then return '1'; end if;
    return '0';
  end function;
  function gate(e : std_logic) return std_logic is
  begin
    if e = '1' then return '1'; end if;
    return 'Z';
  end function;
  function is_z(x : std_logic) return boolean is
  begin
    return x = 'Z';
  end function;
  -- A table of the nine values has no warning
  function convert(x : std_logic) return integer is
  begin
    case x is
      when 'U' => return 1;
      when 'X' => return 2;
      when '0' => return 3;
      when '1' => return 4;
      when 'Z' => return 5;
      when others => return 6;
    end case;
  end function;
  constant KNOWN : integer := convert('Z');
  function convert_match(x : std_logic) return integer is
  begin
    case? x is
      when 'U' => return 1;
      when 'X' => return 2;
      when '0' => return 3;
      when '1' => return 4;
      when 'Z' => return 5;
      when others => return 6;
    end case?;
  end function;
  -- Both sides are known, or a part of one, wherever the 'Z' is
  constant EXACT : boolean := TBL = "0Z" and TBL /= "0X"
    and std_logic_vector'(HIZ & 'X') /= HIZ & HIZ;
  constant ZL : std_logic_vector(1 downto 0) := "ZL";
begin
  s <= 'Z' when en = '0' else '1';
  u1 : entity work.pad port map (s, free);

  eq(0) <= to_b(s = 'Z');
  eq(1) <= to_b('Z' = s);
  eq(2) <= to_b(s = HIZ);
  eq(3) <= to_b(v = "ZZ");
  eq(4) <= to_b(v = TBL);
  eq(5) <= to_b(v = (v'range => 'Z'));
  eq(6) <= to_b(gate(en) = 'Z');
  eq(7) <= to_b(is_z(s));
  eq(8) <= to_b(u = "ZZ");
  eq(9) <= to_b(std_match(v, "0Z"));
  eq(10) <= to_b(r = ('Z', 0.0));
  eq(11) <= to_b(v = ('Z' & v(0)));
  eq(12) <= to_b(v(0) = TBL(i));
  eq(13) <= to_b(TBL(i) = 'Z');
  eq(14) <= to_b(<<signal .t.s : std_logic>> = 'Z');
  eq(18) <= to_b(u = ('Z' & u(0)));
  eq(19) <= to_b(u = ('X' & u(0)));
  eq(20) <= to_b(u <= "ZZ");
  eq(21) <= to_b(std_logic_vector'(v(0) & 'Z') = v(1) & 'Z');
  eq(22) <= to_b((v = "ZZ") = (en = en));
  process (all)
    variable x : std_logic;
  begin
    x := 'Z';
    eq(15) <= to_b(x = 'Z');
    x := gate(en);
    eq(16) <= to_b(x = 'Z');
    eq(17) <= to_b((v & x) = "00Z");
  end process;
  ne(0) <= to_b(s /= 'Z');
  ne(1) <= to_b(HIZ /= s);
  ne(2) <= to_b(v /= "ZZ");
  ne(3) <= to_b(u /= "ZZ");
  ne(4) <= to_b(r /= ('Z', 0.0));
  ne(5) <= to_b(gate(en) /= 'Z');
  ne(6) <= to_b(u /= ('X' & u(0)));

  process (all)
  begin
    case s is
      when 'Z' => c1 <= 1;
      when '0' => c1 <= 0;
      when others => c1 <= 2;
    end case;
    case v is
      when "ZZ" | "Z0" => c2 <= 1;
      when "00" => c2 <= 0;
      when TBL => c2 <= 4;
      when others => c2 <= 2;
    end case;
    case? v is
      when "ZZ" => c4 <= 1;
      when "0-" => c4 <= 0;
      when others => c4 <= 2;
    end case?;
    case v is
      when ZL => c8 <= 1;
      when "Z0" => c8 <= 2;
      when others => c8 <= 3;
    end case;
    -- A constant is known
    case HIZ is
      when '1' => c5 <= 1;
      when 'Z' => c5 <= 5;
      when others => c5 <= 3;
    end case;
  end process;
  with s select c3 <= 1 when 'Z', 0 when '0', 2 when others;
  with HIZ select c6 <= 1 when '1', 5 when 'Z', 2 when others;
  gen : case HIZ generate
    when '1' =>
      c7 <= 1;
    when 'Z' =>
      c7 <= 5;
    when others =>
      c7 <= 3;
  end generate;

  process
  begin
    for k in 0 to 1 loop
      wait for 1 ns;
      assert eq = (0 to 22 => '0') report to_string(eq) severity failure;
      assert ne = "1111111" report to_string(ne) severity failure;
      assert free = '0' severity failure;
      assert c1 = 2 * k and c2 = 0 and c3 = 2 * k and c4 = 0 severity failure;
      assert c5 = 5 and c6 = 5 and c7 = 5 and c8 = 3 severity failure;
      assert KNOWN = 5 and is_z('Z') and EXACT severity failure;
      assert convert(s) = 3 + k and convert_match(s) = 3 + k severity failure;
      en <= '1';
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
