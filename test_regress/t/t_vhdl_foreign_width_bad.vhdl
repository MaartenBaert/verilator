-- DESCRIPTION: Verilator: ports of a component of VHDL that differ from those of the Verilog module
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (io : inout std_logic);
end;

architecture rtl of t is
  component leaf is
    port (
      d : in std_logic_vector(8 downto 0);
      half : in std_logic_vector(4 downto 1);
      q : in std_logic;
      io : out std_logic;
      i : out std_logic;
      r : out std_logic_vector(63 downto 0);
      u : out std_logic_vector(1 downto 0);
      byte_in : in integer range 0 to 255;
      level : in integer;
      amount : out real;
      flag : in boolean
    );
  end component;
begin
  u : leaf port map (d => (others => '0'), half => "0000", q => '0', io => io,
                      byte_in => 1, level => 2, flag => true);
end;
