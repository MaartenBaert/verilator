-- DESCRIPTION: Verilator: types of VHDL that Verilog can use
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity kinds is
  generic (n : natural := 3);
  port (
    count : in integer range -8 to 7;
    flag : in boolean;
    level : in real;
    less : out integer range -9 to 6;
    unflag : out boolean;
    twice : out real
  );
end entity;

architecture rtl of kinds is
  type pair is record
    a, b : std_logic;
  end record;
  -- Verilog does not name these, so they give no message
  signal hidden : pair := ('0', '1');
  signal tiny : integer range 0 to 255 := 200;
  signal negative : integer range -8 to 7 := -3;
  signal ok : boolean := true;
  signal half : real := 0.5;
  signal up : std_logic_vector(0 to 3) := "0111";
  signal off : signed(7 downto 4) := "1001";
  shared variable total : natural := n;
begin
  less <= count - 1;
  unflag <= not flag;
  twice <= level * 2.0;
end architecture;
