-- DESCRIPTION: Verilator: VHDL times mixed with other types
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A physical type mixes with integers only in a product or a quotient, and is not discrete

entity t is end entity;

architecture sim of t is
  signal d : time;
  signal i : integer;
  signal b : boolean;
begin
  process
  begin
    d <= 5;
    d <= i;
    i <= d;
    b <= d > 5;
    d <= d * d;
    d <= d + 1;
    case d is
      when 1 ns => null;
      when others => null;
    end case;
    wait for i;
    d <= integer(d);
    b <= d;
    wait;
  end process;
end architecture;
