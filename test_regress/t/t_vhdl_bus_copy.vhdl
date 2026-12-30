-- DESCRIPTION: Verilator: VHDL copies of a signal that may be 'Z'
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity pad is
  port (data : in std_logic; io : inout std_logic);
end;

architecture a of pad is
begin
  io <= data;  -- Releases the bus only where the source does
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is end;

architecture a of t is
  signal clk, en, d : std_logic := '0';
  signal source, step, alone, joined, behind, through, sampled : std_logic;
  signal first : std_logic := '0';
  signal last : std_logic_vector(1 downto 0) := "00";
begin
  source <= clk when en = '1' else 'Z';
  step <= source;

  alone <= step;
  joined <= source;
  joined <= d when en = '0' else 'Z';
  process (all)
  begin
    behind <= step;
  end process;
  behind <= d when en = '0' else 'Z';
  u_pad : entity work.pad port map (source, through);
  through <= d when en = '0' else 'Z';

  -- A register takes the value that the source has, or a '0'
  process (clk)
  begin
    if rising_edge(clk) then
      sampled <= source;
      first <= d;
    end if;
  end process;

  -- Clocks through copies, which add no delay. A VHDL simulator gives the new value.
  process (alone)
  begin
    if rising_edge(alone) then last(0) <= first; end if;
  end process;
  process (joined)
  begin
    if rising_edge(joined) then last(1) <= first; end if;
  end process;

  process
    procedure check(value : std_logic) is
    begin
      wait for 1 ns;
      assert joined = value and behind = value and through = value severity failure;
    end;
  begin
    check('0');
    d <= '1';
    check('1');
    en <= '1';
    check('0');
    clk <= '1';
    check('1');
    assert alone = '1' and sampled = '1' and first = '1' and last = "00" severity failure;
    clk <= '0';
    d <= '0';
    check('0');
    clk <= '1';
    check('1');
    assert first = '0' and last = "11" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end;
