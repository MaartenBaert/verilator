-- DESCRIPTION: Verilator: objects and values too large for the model
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package pk is
  type table_t is array (0 to 65535, 0 to 65535) of bit;  -- Its width overflows an integer
  type part_t is array (0 to 127) of bit_vector(1048575 downto 0);
  type rec_t is record
    a, b, c, d : part_t;
    e, f, g, h : part_t;
    last : bit;
  end record;
  type open_t is array (natural range <>) of part_t;
  type any_t is record x : bit_vector; end record;
end package;

use work.pk.all;
entity sub is
  port (p : in rec_t;
        o : in open_t);
end entity;
architecture a of sub is
begin
end architecture;

use work.pk.all;
entity t is end entity;
architecture a of t is
  signal m : integer := 7;
  signal whole : bit_vector(natural);  -- More elements than an integer counts
  signal tab : table_t;
  signal rec : rec_t;
  signal parts : open_t(0 to 7);
  signal fits : open_t(0 to 1);  -- 2**28 bits, the most that an object may have
  signal over : bit_vector(0 to 2**28);  -- One more
  signal field : any_t(x(0 to 2**28));
  signal field_fits : any_t(x(0 to 2**28 - 1));
  signal none : open_t(1 to 0);
  function f(n : integer) return table_t is
  begin
    return (others => (others => '0'));
  end function;
begin
  i : entity work.sub port map (rec, parts);
  p : process (m)
    variable big_fits : string(1 to 2**25);
    variable big : string(1 to 2**25 + 1);
  begin
    tab <= table_t'(others => (others => '1'));
    tab <= f(m);
  end process;
end architecture;
