-- DESCRIPTION: Verilator: a type may be too large for the model as long as no object has it
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package pk is
  type any_t is array (natural) of bit;
  type each_t is array (integer) of integer;
  type lut_t is array (0 to 2**30 - 1) of bit_vector(7 downto 0);
  type luts_t is array (0 to 2**30) of lut_t;
  type grid_t is array (natural, natural) of lut_t;
  type both_t is record a : lut_t; b : bit; c : each_t; end record;
  type open_t is array (natural range <>) of lut_t;
  subtype part_t is open_t(0 to 3);
  subtype vec_t is bit_vector(0 to 2**30 + 5);
  subtype text_t is string(1 to 2**29);
end package;

use work.pk.all;
-- Only an instance with another generic is part of the design
entity ram is
  generic (aw : natural := 30);
  port (n : in integer; q : out bit_vector(7 downto 0));
end entity;
architecture rtl of ram is
  type mem_t is array (0 to 2**aw - 1) of bit_vector(7 downto 0);
  type rows_t is array (0 to 3) of mem_t;
  type rec_t is record a, b : mem_t; c : bit; end record;
  signal mem : mem_t;
  signal rows : rows_t;
  signal rec : rec_t;
  signal vec : bit_vector(8 * 2**(aw - 1) downto 0);
  signal none : open_t(1 to 0);
  function last(m : mem_t) return mem_t is
    variable v : mem_t := m;
  begin
    v(v'high) := x"33";
    return v;
  end function;
begin
  process (n)
    variable v : mem_t;
  begin
    v(n) := x"0F";
    v := last(v);
    mem <= v;
    rows <= (1 => v, others => (others => x"00"));
    rec <= (a => v, b => mem_t'(others => x"F0"), c => '1');
    vec <= (others => rec.c);
  end process;
  q <= mem(n) xor rows(1)(mem_t'high) xor rec.b(0);
end architecture;

-- Not part of the design
use work.pk.all;
entity unused is
  port (x : in bit_vector(0 to 3));
end entity;
architecture rtl of unused is
  signal s : both_t;
begin
  s.b <= x(0);
end architecture;

use work.pk.all;
entity t is end entity;
architecture rtl of t is
  type mem_t is array (0 to 2**25 - 1) of bit_vector(7 downto 0);  -- 2**28 bits, the limit
  signal n : integer := 5;
  signal q : bit_vector(7 downto 0);
begin
  r : entity work.ram generic map (4) port map (n, q);
  process
    variable m : mem_t;
  begin
    wait for 1 ns;
    assert lut_t'length = 2**30 and lut_t'high = 2**30 - 1 severity failure;
    assert each_t'low = integer'low and grid_t'high(2) = natural'high severity failure;
    assert part_t'right = 3 and vec_t'right = 2**30 + 5 and text_t'length = 2**29 severity failure;
    assert q = (x"0F" xor x"33" xor x"F0") severity failure;
    m(n) := x"5A";
    m(m'high) := x"A5";
    m(m'high - n) := x"C3";
    assert m(5) = x"5A" and m(2**25 - 1) = x"A5" and m(2**25 - 6) = x"C3" and m(6) = x"00"
      severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
