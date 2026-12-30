-- DESCRIPTION: Verilator: VHDL variable that may be 'Z', read as a value
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A variable has two states, so what may be 'Z' can only be given to a signal

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity t is end entity;
architecture a of t is
  type bus_t is record en : std_logic; data : std_logic_vector(3 downto 0); end record;
  signal en, d, q, is_low, taken, zero : std_logic := '0';
  signal pad, pads, moved, parts : std_logic_vector(3 downto 0);
  signal sum : unsigned(3 downto 0);
  signal count : integer := 0;

  function gate(e, x : std_logic) return std_logic is
  begin
    if e = '1' then return x; end if;
    return 'Z';
  end function;
begin
  -- Accepted
  process (all)
    variable v : std_logic;
    variable w : std_logic_vector(3 downto 0);
    variable b : bus_t;
  begin
    v := 'Z';
    if en = '1' then v := d; end if;
    pad <= (others => v);
    b := ('0', "ZZZZ");
    if d = '1' then b := ('1', "0101"); end if;
    if b.en = '1' then q <= not b.en; else q <= '1'; end if;  -- Only the other element
    zero <= shift_left(unsigned(b.data), 1)(0);  -- The bit that is shifted in
    pads <= b.data;
    w := v & b.data(2 downto 0);
    moved <= w(2 downto 0) & w(3);
    w(3) := d;
    parts <= (others => w(3) and en);  -- Refused: the order of the assignments is not known
  end process;
  -- Refused
  process (all)
    variable v : std_logic;
    variable u : unsigned(3 downto 0);
    variable b : bus_t;
  begin
    v := gate(en, d);
    if v = '0' then is_low <= '1'; else is_low <= '0'; end if;
    u := (others => v);
    sum <= u + 1;
    b := (d, (others => 'Z'));
    if en = '1' then b.data := "0101"; end if;
    taken <= b.en and b.data(0);
    if to_integer(unsigned(b.data)) = 5 then count <= 1; else count <= 0; end if;
  end process;
end architecture;
