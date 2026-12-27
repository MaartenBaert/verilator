-- DESCRIPTION: Verilator: VHDL events and unaffected in unusual places
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
end;

architecture sim of t is
  function to_sl(b : boolean) return std_logic is
  begin
    if b then
      return '1';
    end if;
    return '0';
  end function;
  function event_of(signal s : std_logic) return boolean is
  begin
    return s'event;
  end function;
  type rec_t is record
    f, g : std_logic;
  end record;
  signal clk, s, a : std_logic := '0';
  signal r : rec_t := ('0', '0');
  signal v : std_logic_vector(1 downto 0) := "00";
  signal level, field, held, both, by_call : std_logic;
  signal sel : std_logic_vector(1 downto 0) := "00";
  signal bus_sel : std_logic_vector(1 downto 0);
  signal elements, calls : integer := 0;
begin
  -- An edge as a value lasts until the next event
  level <= to_sl(rising_edge(clk)) when s = '1' else '0';
  field <= '1' when r.f'event else '0';
  held <= unaffected when rising_edge(clk) else a;
  both <= '1' when rising_edge(clk) or rising_edge(s) else unaffected;

  -- One alternative keeps the value, another releases the signal
  with sel select bus_sel <=
    "10" when "00",
    "ZZ" when "01",
    unaffected when others;
  bus_sel <= "01" when sel = "01" else "ZZ";

  -- An event in a wait that another signal resumes too, and of an element
  process
  begin
    wait on v;
    if v(0)'event then
      elements <= elements + 1;
    end if;
  end process;
  process
  begin
    wait until event_of(clk) and s = '1';
    calls <= calls + 1;
  end process;

  process
  begin
    wait for 1 ns;
    assert level = '0' and field = '0' and held = '0' severity failure;
    assert bus_sel = "10" severity failure;
    clk <= '1';
    r.g <= '1';
    v <= "10";
    wait for 1 ns;
    assert level = '0' and field = '0' and both = '1' severity failure;
    assert elements = 0 and calls = 0 severity failure;
    clk <= '0';
    s <= '1';
    r.f <= '1';
    v <= "01";
    a <= '1';
    wait for 1 ns;
    assert level = '0' and field = '1' and held = '1' severity failure;
    assert elements = 1 and calls = 1 report integer'image(calls) severity failure;
    clk <= '1';
    sel <= "01";
    wait for 1 ns;
    assert level = '1' and held = '1' and calls = 2 severity failure;
    assert bus_sel = "01" severity failure;
    clk <= '0';
    sel <= "00";
    wait for 1 ns;
    assert level = '0' and calls = 3 severity failure;
    assert bus_sel = "10" severity failure;
    sel <= "11";
    wait for 1 ns;
    assert bus_sel = "10" severity failure;
    std.env.finish;
    wait;
  end process;
end;
