-- DESCRIPTION: Verilator: VHDL processes that read the signals they drive, and events at time zero
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity sink is
  port (i : in boolean; count : out integer := 0);
end;

architecture rtl of sink is
  signal n : integer := 0;
begin
  process begin
    wait until i;
    n <= n + 1;
  end process;
  count <= n;
end;

library ieee;
use ieee.std_logic_1164.all;

entity dut is
  port (
    clk, rst, en, a, b : in std_logic;
    own_reset, own_first, own_both : out std_logic_vector(1 downto 0) := "00";
    bits, shift : out std_logic_vector(3 downto 0);
    chain, through, latch : out std_logic := '0';
    early : out std_logic_vector(0 to 4) := "00000";
    stable : out std_logic_vector(0 to 6) := "0000000";
    events : out integer);
end;

architecture rtl of dut is
  type pair_t is record
    f, g : std_logic;
  end record;
  signal x, y, z : pair_t := ('0', '0');
  signal v, w : std_logic_vector(3 downto 0) := "0000";
  signal c, d, e, l0, l1 : std_logic := '0';
  signal one, inv, first : std_logic := '0';
  signal high, high2 : std_logic := '1';
  signal low : std_logic := '0';
  signal pair : std_logic_vector(1 downto 0) := "01";
begin
  -- The reset gives g the value of f, which is the one from before the run
  process (clk, rst, x) begin
    if rst = '1' then
      x.f <= '0';
      x.g <= x.f;
    elsif rising_edge(clk) then
      x.f <= a;
    end if;
  end process;
  own_reset <= x.f & x.g;
  process (clk, rst) begin  -- The list lacks y, which synthesis ignores
    if rst = '1' then
      y.g <= y.f;
      y.f <= '0';
    elsif rising_edge(clk) then
      y.f <= a;
    end if;
  end process;
  own_first <= y.f & y.g;
  process (clk, rst, z) begin
    if rst = '1' then
      z.f <= '0';
      z.g <= z.f;
    elsif rising_edge(clk) then
      z.f <= a;
      z.g <= z.f;
    end if;
  end process;
  own_both <= z.f & z.g;

  -- Logic, although the lists lack what the process drives itself
  process (a, b) begin
    v(3) <= v(2);
    v(2) <= v(1);
    v(1) <= v(0) xor b;
    v(0) <= a;
  end process;
  bits <= v;
  process (a) begin
    w <= w(2 downto 0) & a;
  end process;
  shift <= w;
  process (a, b, en) begin
    c <= a;
    case en is
      when '1' => chain <= c;
      when others => chain <= b;
    end case;
  end process;
  process (a)
    variable t : std_logic;
  begin
    t := d;
    d <= a;
    e <= t;
    through <= e;
  end process;
  process (en) begin
    l0 <= a;
    if en = '1' then
      l1 <= l0;
    end if;
  end process;
  latch <= l1;

  -- The event comes before the process waits, but in VHDL that is one delta later
  one <= '1';
  inv <= not one;
  process begin
    first <= '1';
    wait until rising_edge(one);
    early(0) <= first;
  end process;
  process begin
    early(1) <= '0';
    wait until one = '1' or en = '1';
    early(1) <= '1';
    wait;
  end process;
  process begin
    early(2) <= '0';
    wait until rising_edge(one) or falling_edge(inv);
    early(2) <= '1';
    wait;
  end process;
  process begin
    early(3) <= '0';
    wait until one'event;
    early(3) <= '1';
    wait;
  end process;
  process begin  -- One without an event at time zero
    early(4) <= '0';
    wait until rising_edge(clk);
    early(4) <= '1';
    wait;
  end process;

  -- These signals have the value of their driver from the start, which is no event
  high <= '1';
  low <= '0';
  pair <= "01";
  process begin
    wait until rising_edge(high) or falling_edge(low);
    stable(0) <= '1';
  end process;
  process begin
    wait until rising_edge(high2) or falling_edge(low);
    stable(1) <= '1';
  end process;
  process begin
    wait until high = '1';
    stable(2) <= '1';
  end process;
  process begin
    wait until high = '1' or low = '1';
    stable(3) <= '1';
  end process;
  process begin
    wait until pair'event;
    stable(4) <= '1';
  end process;
  process begin
    wait on high, pair;
    stable(5) <= '1';
  end process;
  process (high) begin
    if rising_edge(high) then
      stable(6) <= '1';
    end if;
  end process;

  -- True from the first event on, as nothing evaluates it without an event
  u : entity work.sink port map (clk'event, events);
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end;

architecture sim of t is
  signal clk, rst, en, a, b : std_logic := '0';
  signal own_reset, own_first, own_both : std_logic_vector(1 downto 0);
  signal bits, shift : std_logic_vector(3 downto 0);
  signal chain, through, latch : std_logic;
  signal early : std_logic_vector(0 to 4);
  signal stable : std_logic_vector(0 to 6);
  signal events : integer;
begin
  u : entity work.dut
    port map (clk, rst, en, a, b, own_reset, own_first, own_both, bits, shift, chain,
              through, latch, early, stable, events);

  process
    variable lfsr : std_logic_vector(15 downto 0) := x"ace1";
    variable f, g, h, held, old : std_logic := '0';
    variable edges : integer := 0;
  begin
    wait for 1 ns;
    assert early = "11110" report to_string(early) severity failure;
    for i in 1 to 1000 loop
      old := clk;
      -- One input changes at a time
      case lfsr(2 downto 0) is
        when "000" => rst <= not rst;
        when "001" => en <= not en;
        when "010" | "011" => a <= not a;
        when "100" => b <= not b;
        when others => clk <= not clk;
      end case;
      wait for 1 ns;
      if old /= clk then
        edges := edges + 1;
      end if;
      if rst = '1' then
        f := '0';
        g := '0';
        h := '0';
      elsif old = '0' and clk = '1' then
        h := f;
        f := a;
      end if;
      if en = '1' then
        held := a;
      end if;
      assert own_reset = f & g report "own_reset " & to_string(own_reset) severity failure;
      assert own_first = f & g report "own_first " & to_string(own_first) severity failure;
      assert own_both = f & h report "own_both " & to_string(own_both) severity failure;
      assert bits = (a xor b) & (a xor b) & (a xor b) & a severity failure;
      assert shift = (3 downto 0 => a) report "shift " & to_string(shift) severity failure;
      assert (chain = a and en = '1') or (chain = b and en = '0') severity failure;
      assert through = a and latch = held severity failure;
      assert events = minimum(edges, 1) report "events " & integer'image(events) severity failure;
      lfsr := lfsr(14 downto 0)
              & (lfsr(15) xor lfsr(13) xor lfsr(12) xor lfsr(10));
    end loop;
    assert edges > 100 and early = "11111" severity failure;
    assert stable = "0000000" report "stable " & to_string(stable) severity failure;
    std.env.finish;
    wait;
  end process;
end;
