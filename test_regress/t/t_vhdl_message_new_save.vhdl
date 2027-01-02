-- DESCRIPTION: Verilator: VHDL messages that were printed before a model was saved are not new after that
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2027 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (x, w : in unsigned(7 downto 0); y : out unsigned(7 downto 0));
end entity;

architecture a of t is
begin
  process (all)
  begin
    for i in 0 to to_integer(x(1 downto 0)) loop
      report "x " & integer'image(to_integer(x) + i);
    end loop;
    y <= x + w;
  end process;
end architecture;
