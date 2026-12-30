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

-- Holds a line low, or releases it, through an internal signal
entity device is
  port (low : in std_logic; seen : out std_logic; line : inout std_logic);
end;

architecture a of device is
  signal internal : std_logic;
begin
  internal <= '0' when low = '1' else 'Z';
  line <= internal;
  seen <= to_x01(line);
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is end;

architecture a of t is
  signal clk, en, d : std_logic := '0';
  signal source, step, alone, joined, behind, through, sampled : std_logic;
  signal sda, pad, seen0, seen1 : std_logic;
  signal low0, low1, gate : std_logic := '0';
  signal data, stored, latched : std_logic;
  signal put, get, open_latch, get_latch : std_logic := '0';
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

  -- Two devices on a line with a pull, and pads with one
  u_device0 : entity work.device port map (low0, seen0, sda);
  u_device1 : entity work.device port map (low1, seen1, sda);
  sda <= 'H';
  pad <= source when gate = '1' else 'Z';
  pad <= 'H';

  -- A register or latch stores what the pull gives, and drives it like any other value
  data <= d when put = '1' else 'Z';
  data <= stored when get = '1' else 'Z';
  data <= latched when get_latch = '1' else 'Z';
  process (all)
  begin
    if open_latch = '1' then latched <= data; end if;
  end process;
  data <= 'H';
  process (clk)
  begin
    if rising_edge(clk) then stored <= data; end if;
  end process;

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
    procedure check_line(value : std_logic) is
    begin
      wait for 1 ns;
      assert to_x01(sda) = value and seen0 = value and seen1 = value severity failure;
    end;
  begin
    check_line('1');
    low0 <= '1';
    check_line('0');
    low1 <= '1';
    check_line('0');
    low0 <= '0';
    check_line('0');
    low1 <= '0';
    check_line('1');

    assert to_x01(pad) = '1' severity failure;
    gate <= '1';
    wait for 1 ns;
    assert to_x01(pad) = '1' severity failure;
    en <= '1';
    wait for 1 ns;
    assert to_x01(pad) = '0' severity failure;
    gate <= '0';
    wait for 1 ns;
    assert to_x01(pad) = '1' severity failure;
    en <= '0';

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

    assert stored = '1' severity failure;
    clk <= '0';
    put <= '1';
    wait for 1 ns;
    assert to_x01(data) = '0' severity failure;
    clk <= '1';
    wait for 1 ns;
    put <= '0';
    wait for 1 ns;
    assert stored = '0' and to_x01(data) = '1' severity failure;
    get <= '1';
    wait for 1 ns;
    assert data = '0' severity failure;
    open_latch <= '1';
    wait for 1 ns;
    open_latch <= '0';
    wait for 1 ns;
    get <= '0';
    wait for 1 ns;
    assert latched = '0' and to_x01(data) = '1' severity failure;
    get_latch <= '1';
    wait for 1 ns;
    assert data = '0' severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end;
