-- DESCRIPTION: Verilator: VHDL 'H' that no pull can model
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Only a concurrent assignment of nothing else than 'H' and 'L' is a pull. Written in any other
-- assignment of a signal they are refused, and everywhere else they are '1' and '0'.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (en : in std_logic := 'H'; d : in std_logic_vector(3 downto 0));
end entity;

architecture a of t is
  type rec_t is record a : std_logic; n : integer; end record;
  constant HIGH : std_logic := 'H';
  signal cond, sel, by_process, by_call, after_time, mixed_process : std_logic;
  signal mixed, joined, at_run_time : std_logic_vector(3 downto 0);
  signal elements : unsigned(3 downto 0);
  signal rec : rec_t;
  signal named, stored, compared : std_logic;
  signal ch, ch_if : character;
  signal n : integer range 0 to 3 := 0;

  procedure pull(signal s : out std_logic) is
  begin
    s <= 'H';  -- Refused
  end procedure;
begin
  cond <= '0' when en = '0' else 'H';  -- Refused
  with en select sel <=
    'L' when '1',  -- Refused
    '0' when others;
  process begin
    by_process <= ('H');  -- Refused
    wait;
  end process;
  process (all) begin
    mixed_process <= '0' when en = '1' else 'H';  -- Refused
  end process;
  pull(by_call);
  after_time <= 'H' after 1 ns;  -- Refused
  mixed <= "H0L1";  -- Refused
  joined <= d(2 downto 0) & 'L';  -- Refused
  at_run_time(n) <= 'H';  -- Refused
  elements <= (3 => 'L', others => en);  -- Refused
  rec <= ('H', 3);  -- Refused

  named <= HIGH;
  process (all)
    variable v : std_logic := 'L';
  begin
    stored <= v;
    v := 'H';
  end process;
  compared <= '1' when en = 'H' else '0';
  ch <= 'H';
  ch_if <= 'H' when en = '1' else 'L';
end architecture;
