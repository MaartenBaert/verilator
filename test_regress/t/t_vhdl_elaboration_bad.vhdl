-- DESCRIPTION: Verilator: mistakes that only elaboration finds
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Every name here is declared, and every value has the type that its place needs

library ieee;
use ieee.std_logic_1164.all;

package pack is
  type rec_t is record
    a, b : std_logic;
  end record;
  view rec_view of rec_t is
    a : in;
    b : out;
  end view;

  type other_t is record
    a, c : std_logic;
  end record;
  view other_view of other_t is
    a : in;
    c : out;
  end view;
end package;

library ieee;
use ieee.std_logic_1164.all;
use work.pack.all;

entity viewed is
  port (p : view rec_view);
end entity;

architecture rtl of viewed is
begin
  p.b <= p.a;
end architecture;

entity plain is
end entity;

architecture rtl of plain is
begin
end architecture;

entity indexed is
  generic (type index_t);
end entity;

architecture rtl of indexed is
  type array_t is array (index_t) of bit;
  signal s : array_t;
begin
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use work.pack.all;

entity t is
end entity;

architecture rtl of t is
  -- The entities have no such element and no such generic
  component viewed is
    port (p : view other_view);
  end component;
  component plain is
    generic (n : integer := 1);
  end component;

  subtype nibble_t is std_logic_vector(3 downto 0);
  signal twice : nibble_t(1 downto 0);
  constant no_bounds : std_logic_vector := (others => '0');

  signal s, s2 : std_logic;
  signal v, w : std_logic_vector(3 downto 0);
  constant c : std_logic := '0';
  shared variable sh : std_logic_vector(3 downto 0);

  function count(x : std_logic_vector) return integer is
  begin
    return x'length;
  end function;
  procedure drive(signal x : out std_logic) is
  begin
    x <= '1';
  end procedure;
  procedure drive_input(signal x : in std_logic) is
  begin
    drive(x);
  end procedure;
begin
  u_viewed : viewed port map (p.a => s, p.c => s2);
  u_plain : plain generic map (n => 2);
  u_indexed : entity work.indexed generic map (index_t => real);

  p_constant : process (c)
  begin
    v(0) <= c;
  end process;
  p_shared : process (v, sh(0))
  begin
    v(1) <= sh(0);
  end process;

  p_actual : process
    variable here : std_logic_vector(3 downto 0);
    alias shorter : std_logic_vector(2 downto 0) is here;
  begin
    drive_input(s);
    assert count((others => '0')) = 4;
    wait;
  end process;

  -- This follows from the error of the constant, so it is not reported
  v(no_bounds'range) <= w;
end architecture;
