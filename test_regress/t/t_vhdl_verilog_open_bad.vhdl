-- DESCRIPTION: Verilator: inputs of VHDL entities that Verilog cannot leave open
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

entity opened is
  generic (
    w : positive := 8;
    top : natural := 7;
    user_w : natural := 0
  );
  port (
    ce : in std_logic;
    d : in std_logic_vector(w - 1 downto 0) := x"0f";
    i : in natural range 0 to 7 := top;
    user : in std_logic_vector(user_w - 1 downto 0);
    q : out std_logic
  );
end entity;

architecture rtl of opened is
begin
  q <= ce and d(0) when i > 0 else '0';
end architecture;
