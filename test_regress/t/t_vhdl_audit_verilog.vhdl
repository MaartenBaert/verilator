-- DESCRIPTION: Verilator: the audit of VHDL that Verilog connects
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
entity t_vhdl_audit_verilog_div is
  port (clk : in std_logic;
        d : in std_logic_vector(3 downto 0);
        half : out std_logic;
        r : out std_logic_vector(3 downto 0));
end entity;
architecture rtl of t_vhdl_audit_verilog_div is
  signal h : std_logic := '0';
begin
  process (clk) begin
    if rising_edge(clk) then
      h <= not h;
      r <= d;
    end if;
  end process;
  half <= h;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
entity t_vhdl_audit_verilog_reg is
  port (clk : in std_logic;
        d : in std_logic_vector(3 downto 0);
        q : out std_logic_vector(3 downto 0));
end entity;
architecture rtl of t_vhdl_audit_verilog_reg is
begin
  process (clk) begin
    if rising_edge(clk) then
      q <= d;
    end if;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
entity t_vhdl_audit_verilog_latch is
  port (en : in std_logic;
        d : in std_logic_vector(3 downto 0);
        q : out std_logic_vector(3 downto 0));
end entity;
architecture rtl of t_vhdl_audit_verilog_latch is
begin
  process (en, d) begin
    if en = '1' then
      q <= d;
    end if;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
entity t_vhdl_audit_verilog_other is
  port (en : in std_logic;
        d : in std_logic_vector(3 downto 0);
        q : out std_logic_vector(3 downto 0));
end entity;
architecture rtl of t_vhdl_audit_verilog_other is
begin
  process (en, d) begin
    if en = '1' then
      q <= d;
    end if;
  end process;
end architecture;
