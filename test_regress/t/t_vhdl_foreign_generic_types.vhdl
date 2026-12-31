-- DESCRIPTION: Verilator: generics of a component of VHDL of other types than integer
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity defaults is
end;

architecture test of defaults is
  component show is
    generic (
      w : integer := 8;
      plain : std_logic_vector := "10L1H";
      ranged : unsigned(7 downto 0) := x"A6";
      with_sign : signed(0 to 7) := x"F0";
      flag : std_ulogic := '1';
      text : string := "yes";
      padded : string := "TRUE";
      str : string := "deep";
      ratio : real := 0.5;
      exact : real := 3.0
    );
    port (
      ranged_o : out unsigned(w - 1 downto 0);
      plain_o : out unsigned(4 downto 0);
      negative_o : out std_logic;
      sum_o : out signed(15 downto 0);
      is_o : out std_logic_vector(4 downto 0)
    );
  end component;
  signal ranged : unsigned(7 downto 0);
  signal plain : unsigned(4 downto 0);
  signal negative : std_logic;
  signal sum : signed(15 downto 0);
  signal is_what : std_logic_vector(4 downto 0);
begin
  u : show port map (ranged, plain, negative, sum, is_what);
  process
  begin
    wait for 1 ns;
    assert ranged = x"A6" and plain = "10011" and negative = '0' severity failure;
    assert sum = -8 + 2 + 3 and is_what = "01111" severity failure;
    wait;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity given is
end;

architecture test of given is
  -- Without ranges, which come from the actuals. The leftmost bit is the first one.
  function reversed(a : bit_vector) return bit_vector is
    variable r : bit_vector(a'reverse_range);
  begin
    for i in a'range loop
      r(i) := a(i);
    end loop;
    return r;
  end function;
  component show is
    generic (
      w : integer;
      plain : signed;
      ranged : bit_vector;
      with_sign : signed;
      flag : bit;
      text, padded, str : string;
      ratio, exact : real
    );
    port (
      ranged_o : out unsigned(w - 1 downto 0);
      plain_o : out unsigned(39 downto 0);
      negative_o : out std_logic;
      sum_o : out signed(15 downto 0);
      is_o : out std_logic_vector(4 downto 0)
    );
  end component;
  signal ranged : unsigned(15 downto 0);
  signal plain : unsigned(39 downto 0);
  signal negative : std_logic;
  signal sum : signed(15 downto 0);
  signal is_what : std_logic_vector(4 downto 0);
begin
  u : show
    generic map (
      w => 16,
      plain => to_signed(-3, 40),
      ranged => reversed(x"0123"),
      with_sign => to_signed(100, 8),
      flag => '0',
      text => "",
      padded => "FALSE",
      str => "de" & "ep ",
      ratio => 2.0 ** (-2),
      exact => -real(7)
    )
    port map (ranged, plain, negative, sum, is_what);
  process
  begin
    wait for 1 ns;
    assert ranged = x"C480" and signed(plain) = -3 and negative = '1' severity failure;
    assert sum = 50 + 1 - 7 and is_what = "10000" severity failure;
    wait;
  end process;
end;

entity t is
end;

architecture test of t is
begin
  u_defaults : entity work.defaults;
  u_given : entity work.given;
  process
  begin
    wait for 2 ns;
    report "All checks passed";
    std.env.finish;
  end process;
end;
