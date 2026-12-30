-- DESCRIPTION: Verilator: package instance with an actual that is not static
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package counted is
  generic (step : integer);
  function add(a : integer) return integer;
end package;

package body counted is
  function add(a : integer) return integer is
  begin
    return a + step;
  end function;
end package body;

entity t is
  port (
    a : in integer;
    o : out integer
  );
end entity;

architecture rtl of t is
  signal s : integer := 3;
  package p is new work.counted generic map (step => s);
  constant c : integer := p.add(3);
begin
  o <= p.add(a) + c;
end architecture;
