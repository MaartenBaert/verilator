-- DESCRIPTION: Verilator: an alias is declared without the values that its name depends on
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
package pk is
  type rec_t is record a : bit_vector(1 downto 0); b : integer; end record;
  type ints_t is array (natural range <>) of integer;
  type recs_t is array (0 to 1) of rec_t;
  constant rc : rec_t;
  constant v : bit_vector(7 downto 0);
  constant t : ints_t(0 to 3);
  constant rs : recs_t;
  alias whole : bit_vector(1 to 8) is v;
  alias hi : bit_vector(3 downto 0) is v(7 downto 4);
  alias b0 : bit is v(0);
  alias r0 : integer is rc.b;
  alias ra : bit_vector(0 to 1) is rc.a;
  alias t2 : integer is t(2);
  alias mid : ints_t(1 to 2) is t(1 to 2);
  alias deep : bit is rs(1).a(1);
  alias of_hi : bit_vector(0 to 1) is hi(2 downto 1);
end package;
package body pk is
  constant rc : rec_t := ("10", 5);
  constant v : bit_vector(7 downto 0) := x"A5";
  constant t : ints_t(0 to 3) := (1, 2, 3, 4);
  constant rs : recs_t := (("00", 1), ("10", 2));
end package body;

-- The names are only right for the generics of the instance
entity e is
  generic (w : integer := 4; at : integer := 9);
  port (x : in bit_vector(w - 1 downto 0);
        y, z : out bit_vector(3 downto 0));
end entity;
architecture rtl of e is
  signal n8 : bit_vector(7 downto 4);
  type mem_t is array (0 to w - 1) of bit_vector(3 downto 0);
  signal mem : mem_t := (others => "0110");
  alias unused : bit_vector(3 downto 0) is x(7 downto 4);
  alias unused1 : bit is x(at);
  alias unused2 : bit_vector(3 downto 0) is mem(at);
  alias shorter : bit_vector(3 downto 0) is x(w - 1 downto 4);
  alias hi : bit_vector(3 downto 0) is x(n8'range);
  alias word : bit_vector(3 downto 0) is mem(7);
begin
  g : if w >= 8 generate
    alias inner : bit_vector(0 to 3) is x(7 downto 4);
    alias inner_unused : bit is x(7);
  begin
    y <= hi and inner;
    process (all)
      alias here : bit_vector(3 downto 0) is x(7 downto 4);
    begin
      z <= word xor here;
    end process;
  end generate;
end architecture;

-- Not part of the design
entity unused is
  generic (w : integer := 4);
  port (x : in bit_vector(w - 1 downto 0);
        y : out bit_vector(3 downto 0));
end entity;
architecture rtl of unused is
  alias hi : bit_vector(3 downto 0) is x(7 downto 4);
  alias never : bit is x(9);
begin
  g : if w >= 8 generate
    y <= hi;
  end generate;
end architecture;

use work.pk.all;
entity t is end entity;
architecture rtl of t is
  signal x : bit_vector(7 downto 0) := x"A5";
  signal y, z : bit_vector(3 downto 0);
begin
  u : entity work.e generic map (8, 1) port map (x, y, z);
  process begin
    wait for 1 ns;
    assert y = x"A" and z = x"C" severity failure;
    assert whole = x"A5" and whole(1) = '1' and hi = x"A" and b0 = '1' severity failure;
    assert r0 = 5 and ra = "10" and ra(0) = '1' severity failure;
    assert t2 = 3 and mid(1) = 2 and mid(2) = 3 and deep = '1' and of_hi = "01" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
