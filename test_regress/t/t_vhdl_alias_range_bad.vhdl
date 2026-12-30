-- DESCRIPTION: Verilator: VHDL aliases whose object has another or no known index range
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package p is
  type int_array_t is array (natural range <>) of integer;
  constant late : int_array_t;
  alias late_a : int_array_t is late;  -- Its range is only in the package body
end package;

package body p is
  constant late : int_array_t := (1, 2);
end package body;

use work.p.all;

entity t is
  port (x : in bit_vector(7 downto 4); n : in integer; q : out integer; b : out bit);
end entity;

architecture rtl of t is
  type rec_t is record
    f : bit_vector(6 downto 5);
  end record;
  signal r : rec_t;
  signal v : int_array_t(7 downto 4);
  alias short : bit_vector(2 downto 0) is x(r.f'range);
  alias wrong_way : bit_vector is x(x'reverse_range);

  function dynamic(a : int_array_t; i : natural) return integer is
    alias part : int_array_t is a(i + 1 downto i);
  begin
    return part'length;
  end function;

  function longer(a : bit_vector; i : natural) return bit is
    alias part : bit_vector(2 downto 0) is a(i + 3 downto i);
  begin
    return part(1);
  end function;
begin
  q <= dynamic(v, n);
  b <= longer(x, n) xor wrong_way(5);
end architecture;
