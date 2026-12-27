-- DESCRIPTION: Verilator: VHDL clocks and resets that differ from hardware at startup
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity ff is
  port (clk, d : in std_logic; q : out std_logic);
end;

architecture rtl of ff is
begin
  process (clk) begin
    if rising_edge(clk) then
      q <= d;
    end if;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;

entity inverter is
  port (i : in std_logic; o : out std_logic := '0');
end;

architecture rtl of inverter is
begin
  o <= not i;
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (
    clk, a, b : in std_logic;
    q : out std_logic_vector(0 to 10);
    clean : out std_logic_vector(0 to 5));
end;

architecture rtl of t is
  signal ck_fixed, ck_undriven, ck_inv, div : std_logic := '0';
  signal ck_port, ck_none, x : std_logic;
  signal ck_div, active : std_logic := '1';
  signal ck_bit : bit;
  type flags_t is record
    ck : boolean;
    level : std_logic;
  end record;
  signal flags : flags_t;
  signal ck_bits : bit_vector(1 downto 0);
  signal fixed_rst, v0, v1 : std_logic := '0';
  function same(i : std_logic) return std_logic is
  begin
    return i;
  end function;
begin
  process (clk) begin
    if rising_edge(clk) then
      div <= not div;
      x <= a;
    end if;
  end process;

  ck_fixed <= '1';
  process (ck_fixed) begin  -- VHDLCLOCK: an edge at startup, and none later
    if rising_edge(ck_fixed) then
      q(0) <= '1';
    end if;
  end process;
  process (ck_undriven) begin  -- VHDLCLOCK: never changes
    if rising_edge(ck_undriven) then
      q(1) <= '1';
    end if;
  end process;
  ck_inv <= not clk;  -- VHDLCLOCK: starts as '0'
  process begin
    wait until rising_edge(ck_inv);
    q(2) <= '1';
  end process;
  ck_bit <= not to_bit(clk);  -- VHDLCLOCK: starts as '0'
  process (ck_bit) begin
    if rising_edge(ck_bit) then
      q(3) <= '1';
    end if;
  end process;
  ck_bits(1) <= not to_bit(clk);  -- VHDLCLOCK: starts as '0'
  flags.ck <= clk = '0';  -- VHDLCLOCK: starts as false
  flags.level <= not clk;  -- A std_logic element starts as 'U'
  process (ck_bits(1)) begin
    if ck_bits(1)'event and ck_bits(1) = '1' then
      q(9) <= '1';
    end if;
  end process;
  process (flags.ck) begin
    if flags.ck'event and flags.ck then
      q(10) <= flags.level;
    end if;
  end process;
  u0 : entity work.inverter port map (clk, ck_port);  -- VHDLCLOCK: o starts as '0'
  process (ck_port) begin
    if rising_edge(ck_port) then
      q(4) <= '1';
    end if;
  end process;
  active <= not a;  -- VHDLCLOCK: starts as '1'
  process (clk, active) begin
    if active = '1' then
      q(5) <= '0';
    elsif rising_edge(clk) then
      q(5) <= b;
    end if;
  end process;
  u1 : entity work.ff port map (std_logic'(clk), x, q(6));  -- VHDLCLOCK: a delta more
  process (all)  -- VHDLAUDIT: v is a latch
    variable v : std_logic := '0';
  begin
    if a = '1' then
      v := b;
    end if;
    if rising_edge(clk) then
      q(7) <= v;
    end if;
  end process;
  process (a) begin  -- VHDLSENS: v0 and v1, a loop
    v0 <= a;
    v1 <= v0 xor v1;
  end process;
  q(8) <= v1;

  -- Without a warning
  ck_none <= not clk;
  process (ck_none) begin
    if rising_edge(ck_none) then
      clean(0) <= '1';
    end if;
  end process;
  ck_div <= not div;
  process (ck_div) begin
    if rising_edge(ck_div) then
      clean(1) <= '1';
    end if;
  end process;
  fixed_rst <= '0';
  process (clk, fixed_rst) begin
    if fixed_rst = '1' then
      clean(2) <= '0';
    elsif rising_edge(clk) then
      clean(2) <= a;
    end if;
  end process;
  u2 : entity work.ff port map ((clk), x, clean(3));
  u3 : entity work.ff port map (std_ulogic(clk), x, clean(4));
  u4 : entity work.ff port map (same(clk), x, clean(5));
  process (a) begin  -- Drives nothing
    assert b = '0' report "b" severity note;
  end process;
end;
