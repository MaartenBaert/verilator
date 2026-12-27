-- DESCRIPTION: Verilator: VHDL array attribute of a prefix with a call that has an effect
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
  port (clk : in bit; o : out integer; n : out integer);
end entity t;

architecture rtl of t is
begin
  process (clk)
    variable count : integer := 0;
    variable vec : bit_vector(7 downto 0);
    impure function vector(a : integer) return bit_vector is
    begin
      count := count + a;
      return vec;
    end function;
    impure function index return integer is
    begin
      count := count + 1;
      return 3;
    end function;
  begin
    if clk'event and clk = '1' then
      o <= vector(1)'length;
      o <= vec(index downto 0)'length;
      n <= count;
    end if;
  end process;
end architecture rtl;
