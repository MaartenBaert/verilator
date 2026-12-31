-- DESCRIPTION: Verilator: VHDL units that only a Verilog module needs
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity unused is
  port (x : in integer; y : out integer);
end entity unused;

architecture rtl of unused is
begin
  y <= x'delayed(3 ns) ** x;
end architecture rtl;

package leaf is
  constant flip : bit_vector(3 downto 0) := "0101";
end package leaf;

use work.leaf.all;

entity inverter is
  port (a : in bit_vector(3 downto 0); y : out bit_vector(3 downto 0));
end entity inverter;

architecture rtl of inverter is
begin
  y <= a xor flip;
end architecture rtl;
