-- DESCRIPTION: Verilator: null operands that the functions of std_logic_arith do not accept
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.std_logic_arith.all;

entity sub is
  generic (w : integer := 0);  -- Only an error where an instance has it
  port (v : in unsigned(8 downto 0);
        n : in unsigned(w - 1 downto 0);
        o : out unsigned(8 downto 0));
end entity;
architecture a of sub is
begin
  o <= v + n;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.std_logic_arith.all;

entity t is
  port (cy : in std_logic;
        v : in unsigned(8 downto 0);
        s : in signed(8 downto 0);
        o1, o2, o3, o4 : out unsigned(8 downto 0);
        o5 : out signed(8 downto 0));
end entity;
architecture a of t is
  signal n : unsigned(0 downto 1);
  signal m : signed(0 downto 1);
begin
  u : entity work.sub generic map (3) port map (v, v(2 downto 0), o1);
  o2 <= v + conv_unsigned(cy, v(8 downto 32)'length);
  o3 <= n - v;
  o4 <= n * v;
  o5 <= s + m;
end architecture;
