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
