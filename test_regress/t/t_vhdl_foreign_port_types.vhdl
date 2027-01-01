-- DESCRIPTION: Verilator: ports of a Verilog module that are numbers or booleans in the component
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture test of t is
  type small is range -20 to 20;
  subtype byte is integer range 0 to 255;
  component leaf is
    port (
      i : in integer;
      n : in natural;
      s : in small;
      u : in byte;
      b, c : in boolean;
      r : in real;
      di : in integer := 7;
      db : in boolean := false;
      dr : in real := 2.5;
      oe : in std_logic;
      oi, q : out integer;
      os : out small;
      ou : out byte;
      ob, oc : out boolean;
      r4 : out real;
      odi : out integer;
      odb : out boolean;
      odr : out real;
      io : inout integer;
      iob : inout boolean
    );
  end component;
  signal i, k : integer := 0;
  signal n : natural := 0;
  signal s, os : small := 0;
  signal u, ou, ou2 : byte := 9;
  signal b, ob, oc, ob2, oc2, odb, odb2, iob : boolean := false;
  signal r, r4, odr, oi_real, odr2 : real := 0.0;
  signal oi, q, odi, odi2, io : integer := 0;
begin
  u_signals : leaf
    port map (i => i, n => n, s => s, u => u, b => b, c => i > 2, r => r, oe => '1',
              oi => oi, q => q, os => os, ou => ou, ob => ob, oc => oc, r4 => r4,
              odi => odi, odb => odb, odr => odr, io => io, iob => iob);
  -- Expressions, constants, a type conversion, and open ports
  u_values : leaf
    port map (i => i * 2 - 1, n => 3, s => -4, u => 255, b => true, c => not b, r => 3.0,
              di => i, db => b, dr => r + 1.0, oe => '0', real(oi) => oi_real, ou => ou2,
              ob => ob2, oc => oc2, odi => odi2, odb => odb2, odr => odr2);
  process
  begin
    for m in -3 to 3 loop
      i <= m * 7;
      n <= m + 5;
      s <= small(m * 6);
      u <= 100 + m;
      b <= m mod 2 = 0;
      r <= real(m) * 1.5;
      wait for 1 ns;
      assert oi = i + 1 and q = n * 2 and integer(os) = m * 3 and ou = u - 1 severity failure;
      assert ob = (not b) and oc = (i > 2) and r4 = r / 4.0 severity failure;
      assert odi = 7 and not odb and odr = 2.5 severity failure;  -- As the component has it
      assert io = i and iob = b severity failure;
      assert oi_real = real(i * 2) and ou2 = 254 and not ob2 and oc2 = (not b) severity failure;
      assert odi2 = i and odb2 = b and odr2 = r + 1.0 severity failure;
    end loop;
    report "All checks passed";
    std.env.finish;
  end process;
end architecture;
