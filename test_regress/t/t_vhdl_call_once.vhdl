-- DESCRIPTION: Verilator: VHDL expressions that hun copies or drops, with calls that have an effect
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity t;

architecture sim of t is
  type ints_t is array (0 to 7) of integer;
  type flags_t is array (boolean) of integer;
  signal waves : ints_t := (others => 0);
  signal bits : unsigned(7 downto 0) := x"00";
begin
  process
    variable calls : integer := 0;
    variable result : integer := 0;
    variable flags : flags_t := (others => 0);
    variable vec : unsigned(7 downto 0) := x"5a";
    variable none : unsigned(0 downto 1);

    -- The number of calls so far
    impure function n return integer is
    begin
      calls := calls + 1;
      return calls;
    end function;
    impure function odd return boolean is
    begin
      return n mod 2 = 1;
    end function;
    impure function nv return unsigned is
    begin
      return to_unsigned(n, 8);
    end function;
    impure function empty return unsigned is
    begin
      calls := calls + 1;
      return none;
    end function;
    procedure set(variable a : out integer; b : in integer) is
    begin
      a := b;
    end procedure;
    procedure check(what : string; expected : integer) is
    begin
      assert calls = expected report what & ": " & integer'image(calls) & " calls"
        severity failure;
      calls := 0;
    end procedure;
  begin
    -- Targets whose value has no effect
    flags(odd) := 5;
    check("target", 1);
    assert flags(true) = 5 severity failure;
    set(flags(odd), 7);
    check("actual", 1);
    assert flags(true) = 7 severity failure;

    -- One selector for all choices
    calls := 5;
    case? nv is
      when "0000010-" => result := 1;
      when "0000011-" => result := 2;
      when "00001---" => result := 3;
      when others => result := 4;
    end case?;
    check("case?", 6);
    assert result = 2 severity failure;
    with nv select? result :=
      1 when "0000-1--",
      2 when "0000-0-1",
      3 when others;
    check("select?", 1);
    assert result = 2 severity failure;
    case? (nv xor "00000001") is
      when "0000001-" => result := 1;
      when "0000000-" => result := 2;
      when others => result := 3;
    end case?;
    check("case? with an operator", 1);
    assert result = 2 severity failure;

    -- One target for all elements of a waveform
    waves(n) <= 5 after 1 ns, 6 after 2 ns, 7 after 3 ns;
    check("waveform", 1);
    bits(n + 1 downto n) <= "11", "01" after 2 ns;
    check("slice", 2);
    wait for 1500 ps;
    assert waves = (0, 5, 0, 0, 0, 0, 0, 0) and bits = "00000100" severity failure;
    wait for 1 ns;
    assert waves = (0, 6, 0, 0, 0, 0, 0, 0) and bits = "00000100" severity failure;
    wait for 1 ns;
    assert waves = (0, 7, 0, 0, 0, 0, 0, 0) severity failure;

    -- Operands that do not decide the value
    assert not is_x(nv) severity failure;
    check("is_x", 1);
    assert vec(n + 5 downto 0)(1) = '1' severity failure;
    check("bounds", 1);
    vec(7 downto 8) := empty;
    check("null value", 1);

    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture sim;
