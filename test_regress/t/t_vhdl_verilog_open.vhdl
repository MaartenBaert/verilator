-- DESCRIPTION: Verilator: inputs of VHDL entities that Verilog leaves open
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

package opened_types is
  type config is record
    mode : std_logic_vector(3 downto 0);
    fast : boolean;
  end record;
  function double(n : natural) return natural;
end package;

package body opened_types is
  function double(n : natural) return natural is
  begin
    return n * 2;
  end function;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.opened_types.all;

entity opened is
  generic (n : natural := 4);
  port (
    ce : in std_logic := '1';
    d : in std_logic_vector(3 downto 0) := (3 | 0 => '1', others => '0');
    c : in config := (mode => x"6", fast => true);
    i : in integer range 0 to 15 := double(n) mod 16;
    r : in real := real(n) / 2.0;
    q : out std_logic_vector(7 downto 0);
    v : out std_logic_vector(15 downto 0)
  );
end entity;

architecture rtl of opened is
begin
  q <= d & "000" & ce;
  v <= c.mode & std_logic_vector(to_unsigned(i, 4))
       & "001" & std_logic_vector(to_unsigned(integer(r * 2.0) * 2 mod 32, 5)) when c.fast else (others => '0');
end architecture;
