-- DESCRIPTION: Verilator: entities that a Verilog module cannot instantiate
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package types is
  type pair is record
    a, b : bit;
  end record;
  view forward of pair is
    a : in;
    b : out;
  end view;
end package types;

use work.types.all;

entity leaf is
  generic (n : integer := 1);
  port (
    q : out bit;
    p : view forward
  );
end entity leaf;

architecture rtl of leaf is
begin
  q <= '1' when n = 1 else '0';
  p.b <= p.a;
end architecture rtl;

entity open_port is
  port (
    a : in bit_vector;
    q : out bit
  );
end entity open_port;

architecture rtl of open_port is
begin
  q <= a(a'left);
end architecture rtl;

entity t is
  port (q : out bit_vector(3 downto 0));
end entity t;

architecture rtl of t is
  component child is
    port (q, r : out bit);
  end component;
  signal p : work.types.pair;
begin
  u0 : entity work.leaf generic map (n => 2) port map (q => q(0), p => p);
  u1 : entity work.open_port port map (a => "10", q => q(1));
  u2 : child port map (q => q(2), r => q(3));
end architecture rtl;
