-- DESCRIPTION: Verilator: VHDL choices that cover a subtype
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Choices only have to cover the values of the subtype (IEEE 1076-2008 10.9): a range of an
-- enumeration, or the one value of a null array

entity t is
end entity;

architecture test of t is
  type letters is (a, b, c, d);
  subtype mid is letters range b to c;
  subtype down is letters range c downto b;
  subtype none is bit_vector(2 downto 3);
  constant K : mid := c;
  constant E : none := "";
  signal m : mid := b;
  signal w : down := c;
  signal n : none;
  signal o, p, q, r : integer := 0;
  signal g, h : bit;
begin
  process (m)
  begin
    case m is
      when b => o <= 1;
      when c => o <= 2;
    end case;
  end process;
  with m select p <= 1 when b, 2 when c;
  with w select r <= 1 when b, 2 when c;
  process (n)
  begin
    case n is
      when "" => q <= 5;
    end case;
  end process;
  gen : case K generate
    when b =>
      g <= '0';
    when c =>
      g <= '1';
  end generate;
  gen_null : case E generate
    when "" =>
      h <= '1';
  end generate;

  process
  begin
    wait for 1 ns;
    assert o = 1 and p = 1 and q = 5 and r = 2 and g = '1' and h = '1' severity failure;
    m <= c;
    w <= b;
    wait for 1 ns;
    assert o = 2 and p = 2 and r = 1 severity failure;
    std.env.finish;
  end process;
end architecture;
