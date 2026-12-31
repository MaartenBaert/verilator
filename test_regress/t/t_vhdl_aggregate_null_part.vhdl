-- DESCRIPTION: Verilator: null arrays as elements and parts of an aggregate
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is end entity;
architecture rtl of t is
  type ints_t is array (natural range <>) of integer;
  type texts_t is array (natural range <>) of string(1 to 0);
  type pair_t is array (0 to 1) of bit_vector(0 downto 1);
  type rec_t is record a : bit_vector(1 to 0); b : bit; end record;
  signal i : bit_vector(7 downto 0) := x"A5";
  signal v : ints_t(1 to 3) := (4, 5, 6);
  signal none : ints_t(1 to 0);
  signal first, last, both : bit_vector(3 downto 0);
  signal w : ints_t(0 to 3);
  signal texts : texts_t(0 to 1) := ("", "");
  signal pair : pair_t := (others => "");
  signal rec : rec_t := (a => "", b => '1');
  constant c : bit_vector(0 to 1) := ("", '1', "", '0', "");
  function join(a, b : bit_vector) return bit_vector is
    variable r : bit_vector(1 to a'length + b'length);
  begin
    r := (a, b);
    return r;
  end function;
begin
  first <= (i(1 downto 3), i(3), i(2), i(1), i(0));
  last <= (i(3 downto 2), i(1 downto 0), i(0 downto 1));
  both <= (i(0 downto 1), i(7 downto 4), i(0 downto 1));
  w <= (none, v, none, 7);
  process
  begin
    wait for 1 ns;
    assert first = x"5" and last = x"5" and both = x"A" severity failure;
    assert w = (4, 5, 6, 7) severity failure;
    assert texts'length = 2 and pair = pair_t'("", "") and rec.b = '1' severity failure;
    assert c = "10" severity failure;
    assert join(i(3 downto 0), "") = x"5" and join("", i(7 downto 4)) = x"A" severity failure;
    assert join("", "")'length = 0 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
