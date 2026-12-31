-- DESCRIPTION: Verilator: generics that Verilog cannot set
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

entity sub is
  generic (
    n : positive;
    b : boolean := false;
    v : std_logic_vector(3 downto 0) := "0000";
    s : string := "";
    r : real := 0.0
  );
  port (q : out std_logic_vector(n - 1 downto 0));
end entity sub;

architecture rtl of sub is
begin
  q <= (others => v(0));
end architecture rtl;

library ieee;
use ieee.std_logic_1164.all;

entity ranges is
  generic (
    b : boolean range true to true := true;
    l : std_logic range 'U' to '0' := '0';
    r : real range -1.0 to 1.0e18 := 0.0
  );
  port (q : out std_logic_vector(3 downto 0));
end entity ranges;

architecture rtl of ranges is
begin
  q <= "0001" when b and l = '0' and r < 1.0 else "0000";
end architecture rtl;
