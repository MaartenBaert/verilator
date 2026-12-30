-- DESCRIPTION: Verilator: VHDL entities below a Verilog top with blocks of its own
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity inverter is
  port (
    a : in std_logic_vector(3 downto 0);
    y : out std_logic_vector(3 downto 0)
  );
end entity;

architecture rtl of inverter is
begin
  y <= not a;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t_vhdl_verilog_top_counter is
  port (
    clk : in std_logic;
    d : in std_logic_vector(3 downto 0);
    q : out std_logic_vector(3 downto 0);
    n : out std_logic_vector(3 downto 0)
  );
end entity;

architecture rtl of t_vhdl_verilog_top_counter is
  signal r : std_logic_vector(3 downto 0);
begin
  process (clk)
  begin
    if rising_edge(clk) then
      r <= d;
    end if;
  end process;
  q <= r;
  u_inverter : entity work.inverter port map (a => r, y => n);
end architecture;

library ieee;
use ieee.std_logic_1164.all;

-- With a clock from a register, and a signal that the sensitivity list leaves out
entity t_vhdl_verilog_top_divided is
  port (
    clk : in std_logic;
    d : in std_logic_vector(3 downto 0);
    q : out std_logic_vector(3 downto 0)
  );
end entity;

architecture rtl of t_vhdl_verilog_top_divided is
  signal half : std_logic := '0';
  signal r : std_logic_vector(3 downto 0);
  signal s : std_logic_vector(3 downto 0);
begin
  process (clk)
  begin
    if rising_edge(clk) then
      half <= not half;
      r <= d;
    end if;
  end process;
  process (half)
  begin
    if rising_edge(half) then
      s <= r;
    end if;
  end process;
  process (s)
  begin
    q <= s xor (s'range => half);
  end process;
end architecture;
