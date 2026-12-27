-- DESCRIPTION: Verilator: slices whose width depends on a variable that may have changed
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (v : in std_logic_vector(31 downto 0); s : in integer range 0 to 7; c : in std_logic;
        y : out std_logic_vector(23 downto 0));
end entity;

architecture rtl of t is
  function same(a : std_logic_vector) return std_logic_vector is begin return a; end function;
begin
  process (all)
    variable p, q : integer range 0 to 15;
    alias pa : integer is p;
    procedure set(o : out integer) is begin o := 1; end procedure;
    procedure step is begin p := p / 2; end procedure;
  begin
    y <= (others => '0');
    p := s; q := p + 3;
    if c = '1' then pa := 0; end if;
    y(3 downto 0) <= same(v(q downto p));  -- 4 bits only without the branch
    p := s; q := p + 3; set(p);
    y(7 downto 4) <= same(v(q downto p));
    p := s; q := p + 3; step;
    y(11 downto 8) <= same(v(q downto p));
    p := s; q := p + 3;
    for i in 0 to 1 loop
      y(15 downto 12) <= same(v(q downto p));  -- Right only in the first iteration
      if c = '1' then p := 0; end if;
    end loop;
    p := s; q := p + 3;
    case c is
      when '1' => q := 5;
      when others => null;
    end case;
    y(19 downto 16) <= same(v(q downto p));
  end process;
end architecture;
