-- DESCRIPTION: Verilator: VHDL signals that are assigned to themselves
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.env.all;

entity t is
end entity;

-- A hold, as in `q <= q`, cancels an assignment before it, so that what decides about the hold
-- decides about the value too. Each pair of q is the same logic with and without one.
architecture rtl of t is
  subtype nibble is std_logic_vector(3 downto 0);
  type nibbles is array (natural range <>) of nibble;
  signal clk, rst, c, e : std_logic := '0';
  signal d : nibble := x"0";
  signal q, r : nibbles(0 to 7) := (others => x"0");
  signal p : nibbles(0 to 1) := (others => x"0");
  signal bus1, bus2, own : std_logic := 'Z';
begin
  process (all) begin  -- Beside a register of its own
    q(0) <= d;
    if c = '1' then
      q(0) <= q(0);
    end if;
    if rising_edge(clk) then
      p(0) <= d;
    end if;
  end process;
  process (all) begin
    if c = '0' then
      r(0) <= d;
    end if;
  end process;

  process (all) begin  -- In a case, and after the edge
    if rising_edge(clk) then
      p(1) <= d;
    end if;
    q(1) <= d;
    case c is
      when '1' => q(1) <= q(1);
      when others => null;
    end case;
  end process;
  r(1) <= r(0);

  process (all) begin  -- Replaced in turn, and only some bits
    q(2) <= d;
    if c = '1' then
      q(2)(2 downto 1) <= q(2)(2 downto 1);
    end if;
    if e = '1' then
      q(2)(1) <= d(0);
    end if;
  end process;
  process (all) begin
    (r(2)(3), r(2)(0)) <= std_logic_vector'(d(3) & d(0));
    if c = '0' then
      r(2)(2) <= d(2);
    end if;
    if e = '1' then
      r(2)(1) <= d(0);
    elsif c = '0' then
      r(2)(1) <= d(1);
    end if;
  end process;

  process (all) begin  -- In a loop that it ends
    q(3) <= d;
    for i in 0 to 1 loop
      if (c and d(i)) = '1' then
        q(3) <= q(3);
        exit;
      end if;
    end loop;
  end process;
  process (all) begin
    if (c and (d(0) or d(1))) = '0' then
      r(3) <= d;
    end if;
  end process;

  process (clk, rst) begin  -- A register
    if rst = '1' then
      q(4) <= x"0";
    elsif rising_edge(clk) then
      q(4) <= d;
      if e = '1' then
        q(4) <= q(4);
      end if;
    else
      q(4) <= q(4);
    end if;
  end process;
  process (clk, rst) begin
    if rst = '1' then
      r(4) <= x"0";
    elsif rising_edge(clk) and e = '0' then
      r(4) <= d;
    end if;
  end process;

  process (all) begin  -- It cancels the reset too, until c falls
    if rst = '1' then
      q(5) <= x"0";
    elsif rising_edge(clk) then
      q(5) <= d;
    end if;
    if c = '1' then
      q(5) <= q(5);
    end if;
  end process;
  process (all) begin
    if rst = '1' then
      if c = '0' then
        r(5) <= x"0";
      end if;
    elsif rising_edge(clk) and c = '0' then
      r(5) <= d;
    end if;
  end process;

  process (all) begin  -- Without another assignment before it
    q(6) <= q(6);
    if c = '1' then
      q(6) <= d;
    else
      q(6) <= q(6);
    end if;
  end process;
  process (all) begin
    if c = '1' then
      r(6) <= d;
    end if;
  end process;

  process (clk) begin  -- With a delay, where it also cancels what is scheduled
    if rising_edge(clk) then
      q(7) <= d after 100 ps;
      if e = '1' then
        q(7) <= q(7) after 100 ps;
      end if;
    else
      q(7) <= q(7) after 100 ps;
    end if;
  end process;
  process (clk) begin
    if rising_edge(clk) and e = '0' then
      r(7) <= d after 100 ps;
    end if;
  end process;

  -- With another driver it is no hold: the process takes over the value that the other one gives
  bus1 <= d(0) when c = '1' else 'Z';
  process (clk) begin
    if rising_edge(clk) then
      if rst = '1' then
        bus1 <= 'Z';
      else
        bus1 <= bus1;
      end if;
    end if;
  end process;
  bus2 <= d(0) when c = '1' else 'Z';
  bus2 <= own;
  process (clk) begin
    if rising_edge(clk) then
      if rst = '1' then
        own <= 'Z';
      else
        own <= bus2;
      end if;
    end if;
  end process;

  process
    variable random : unsigned(15 downto 0) := x"ace1";
    variable changes : natural := 0;
    variable old : nibbles(0 to 7);
  begin
    for i in 0 to 999 loop
      random := (random(0) xor random(2) xor random(3) xor random(5)) & random(15 downto 1);
      -- One at a time, as the order of changes would decide the value of a latch
      case to_integer(random(6 downto 4)) is
        when 0 | 1 => d <= std_logic_vector(random(10 downto 7));
        when 2 | 3 => clk <= not clk;
        when 4 => rst <= not rst;
        when 5 | 6 => c <= not c;
        when others => e <= not e;
      end case;
      wait for 1 ns;
      for k in q'range loop
        assert q(k) = r(k) report "q(" & integer'image(k) & ") at step " & integer'image(i)
          severity failure;
      end loop;
      assert to_x01(bus1) = to_x01(bus2) report "bus at step " & integer'image(i) severity failure;
      if q /= old then
        changes := changes + 1;
      end if;
      old := q;
    end loop;
    assert changes > 200 report "too few changes" severity failure;
    report "*-* All Finished *-*";
    finish;
  end process;
end architecture;
