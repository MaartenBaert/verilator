-- DESCRIPTION: Verilator: a bind in Verilog to an entity that has several modules
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity leaf is
  generic (n : integer := 1);
  port (a : in bit; q : out bit);
end entity leaf;

architecture first of leaf is
begin
  q <= a when n > 0 else '0';
end architecture first;

architecture last of leaf is
begin
  q <= not a when n > 0 else '0';
end architecture last;

entity no_default is
  generic (n : integer);
  port (a : in bit; q : out bit);
end entity no_default;

architecture rtl of no_default is
begin
  q <= a when n > 0 else '0';
end architecture rtl;

entity open_port is
  port (a : in bit_vector; q : out bit);
end entity open_port;

architecture rtl of open_port is
begin
  q <= a(a'left);
end architecture rtl;

entity t is
end entity t;

architecture sim of t is
  signal a : bit_vector(2 downto 0) := "001";
  signal q : bit_vector(0 to 6);
begin
  u0 : entity work.leaf port map (a(0), q(0));
  u1 : entity work.leaf generic map (n => 2) port map (a(0), q(1));
  u2 : entity work.leaf generic map (n => 3) port map (a(0), q(2));
  u3 : entity work.leaf(first) port map (a(0), q(3));
  u4 : entity work.no_default generic map (n => 4) port map (a(0), q(4));
  u5 : entity work.open_port port map (a, q(5));
  u6 : entity work.open_port port map (a(1 downto 0), q(6));
  check : process
  begin
    wait for 1 ns;
    assert q = "0001100" severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;
