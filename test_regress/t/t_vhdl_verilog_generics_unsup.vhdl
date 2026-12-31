-- DESCRIPTION: Verilator: what an instance with generics of VHDL does not support
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

package types is
  type color is (red, green);
end package types;

use work.types.all;

entity colored is
  generic (c : color := red);
  port (q : out bit);
end entity colored;

architecture rtl of colored is
begin
  q <= '1' when c = red else '0';
end architecture rtl;

entity sub is
  generic (n : positive := 1);
  port (q : out bit_vector(n - 1 downto 0));
end entity sub;

architecture rtl of sub is
begin
  q <= (others => '1');
end architecture rtl;
