-- DESCRIPTION: Verilator: generics of a component of VHDL that differ from the parameters of the Verilog module
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (a : in std_logic);
end;

architecture rtl of t is
  component leaf is
    generic (
      w : natural := 9;
      wide : std_logic_vector := x"12";
      narrow : bit := '1';
      any : signed := "101";
      number : unsigned(7 downto 0) := x"01";
      exact : unsigned(63 downto 0) := x"3FF0000000000000";
      str : integer := 5;
      text : string := "abcd";
      byte : real := 2.0
    );
    port (a : in std_logic);
  end component;
  component alone is  -- Without ports
    generic (
      vec : std_logic_vector := "100000001";
      txt : std_logic_vector := "100000001";
      nuls : string := NUL & "A" & NUL & "B";
      one : string := (1 => NUL);
      none : string := "";
      packed : string := NUL & "A"
    );
  end component;
begin
  v : alone;
  w : alone generic map (vec => x"01", txt => x"41", nuls => "A", one => "B");
  u : leaf port map (a);
end;
