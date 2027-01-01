-- DESCRIPTION: Verilator: VHDL calls whose value takes the place of the result variable
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;

entity t_vhdl_call_result_unused is
  generic (filename : string := "");
  port (clk : in std_logic;
        we : in std_logic;
        a : in unsigned(1 downto 0);
        d : in std_logic_vector(3 downto 0);
        q : out std_logic_vector(3 downto 0));
end entity;

architecture rtl of t_vhdl_call_result_unused is
  type ram_t is array (0 to 3) of std_logic_vector(3 downto 0);

  impure function read_file return ram_t is
    file f : text open read_mode is filename;
    variable l : line;
    variable b : bit_vector(3 downto 0);
    variable r : ram_t;
  begin
    for i in ram_t'range loop
      readline(f, l);
      read(l, b);
      r(i) := to_stdlogicvector(b);
    end loop;
    return r;
  end function;

  -- Elaboration does not evaluate it, as it may read a file, but leaves out the other branch
  impure function initial return ram_t is
  begin
    if filename'length = 0 then
      return (others => x"5");
    end if;
    return read_file;
  end function;

  signal ram : ram_t := initial;
begin
  process (clk) is
  begin
    if rising_edge(clk) then
      if we = '1' then
        ram(to_integer(a)) <= d;
      end if;
      q <= ram(to_integer(a));
    end if;
  end process;
end architecture;
