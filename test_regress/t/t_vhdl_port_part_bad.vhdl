-- DESCRIPTION: Verilator: VHDL errors of formals that name a part of a port
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The parts have to exist and cover an input port once (IEEE 1076-2008 6.5.7.1)

package pk is
  type words is array (0 to 1) of bit_vector(1 downto 0);
  type nested is record
    w : words;
    k : bit;
  end record;
  type uwords is array (natural range <>) of bit_vector;
end package;

use work.pk.all;

entity sub is
  port (v : in bit_vector(3 downto 0) := "0000";
        n : in nested := (w => ("00", "00"), k => '0'));
end entity;

architecture rtl of sub is
begin
end architecture;

entity one is
  port (a : in bit := '0';
        b : in bit := '0');
end entity;

architecture rtl of one is
begin
end architecture;

entity top is
end entity;

use work.pk.all;

architecture rtl of top is
  component one is
    port (a : in bit);
  end component;
  constant c : uwords := ("01", "101");
  signal x : bit;
  signal y : bit_vector(1 downto 0);
begin
  u1 : entity work.sub port map (v.f => x);
  u2 : entity work.sub port map (v(0) => x, v(3 downto 2) => y);
  u3 : entity work.sub port map (v(1 downto 0) => y, v(1) => x, v(3 downto 2) => y);
  u4 : entity work.sub port map (n.k(0) => x, n.w => ("00", "00"));
  u5 : entity work.sub port map (n.w(0)(2) => x, n.w(1) => y, n.k => x);
  u6 : one port map (x, x);
end architecture;
