-- DESCRIPTION: Verilator: a delayed assignment to a VHDL external name
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity child is end entity;

architecture sim of child is
  signal q : bit;
begin
end architecture;

entity t is end entity;

architecture sim of t is
begin
  dut : entity work.child;
  process
  begin
    <<signal dut.q : bit>> <= '1' after 1 ns;
    wait;
  end process;
end architecture;
