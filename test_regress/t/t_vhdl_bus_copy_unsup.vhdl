-- DESCRIPTION: Verilator: VHDL copies of a signal where a pull or another copy decides
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Where the source is released, another driver or a pull decides

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (clk : in std_logic;
        en : in std_logic;
        d : in std_logic;
        io : inout std_logic);
end;

architecture a of t is
  signal one, two, pulled, step, relay, chained, plain : std_logic;
  signal both, clocked, mixed, idle, buffered, gated, good, parts : std_logic_vector(1 downto 0);
begin
  one <= d when en = '1' else 'Z';
  two <= d when en = '0' else 'Z';
  pulled <= '0' when en = '1' else 'Z';
  pulled <= 'H';
  step <= one;

  both(0) <= one;  -- Refused, nothing has a 'Z' of its own
  both(0) <= two;  -- Refused
  process (clk)
  begin
    if rising_edge(clk) then clocked(0) <= one; end if;  -- Refused
  end process;
  process (all)
  begin
    clocked(0) <= two;  -- Refused
  end process;

  mixed(0) <= pulled;  -- Refused, the pull is weaker than the other driver
  mixed(0) <= d when en = '1' else 'Z';
  io <= pulled;  -- Refused
  idle(0) <= step;  -- Refused, drives '0' against the pull
  idle(0) <= 'H';
  idle(1) <= one after 1 ns;  -- Refused, the same
  idle(1) <= 'H';
  buffered(0) <= pulled when en = '1' else 'Z';  -- Refused, loses the pull

  gated(0) <= step when en = '1' else 'Z';  -- Refused, drives '0' against the pull
  gated(0) <= 'H';
  gated(1) <= 'H';
  process (all)
  begin
    if en = '1' then
      gated(1) <= step;  -- Refused, the same
    else
      gated(1) <= 'Z';
    end if;
  end process;

  relay <= step when en = '1' else 'Z';
  chained <= relay;  -- Refused, may be '0' where the first signal is released
  chained <= 'H';

  plain <= step when en = '1' else 'Z';
  plain <= d when en = '0' else 'Z';
  good(0) <= one;  -- V3Tristate releases the copy
  good(0) <= 'H';
  good(1) <= one when en = '1' else 'Z';
  good(1) <= 'H';
  parts(0) <= one;
  parts(1) <= two;
end;
