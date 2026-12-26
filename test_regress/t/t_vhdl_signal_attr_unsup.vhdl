-- DESCRIPTION: Verilator: transactions of VHDL signals that are not driven by a process
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The transactions of a signal are only known where processes of its unit drive it

entity child is
  port (i : in bit; o : out bit);
end entity;

architecture rtl of child is
begin
  process (i'transaction)
  begin
    o <= i;
  end process;
end architecture;

entity t is end entity;

architecture sim of t is
  signal a, b, w, r : bit;
  signal v : bit_vector(1 downto 0);
  signal o : boolean;
begin
  w <= a and b;
  u : entity work.child port map (w, b);
  process (a, r)
  begin
    r <= a;
    v <= a & r;
    o <= r'active;  -- Supported
    o <= w'active;
    o <= b'quiet(1 ns);
    o <= v(0)'active;
  end process;
end architecture;
