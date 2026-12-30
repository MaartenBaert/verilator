-- DESCRIPTION: Verilator: VHDL processes that are no register, latch or logic
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package pkg is
  signal shared_s : std_logic;
end;

library ieee;
use ieee.std_logic_1164.all;

entity driver is
  port (i : in std_logic);
end;

architecture rtl of driver is
begin
  work.pkg.shared_s <= i;
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (
    clk, rst, a, b : in std_logic;
    once, levels, runs, pulse, latched, arst, call, conc : out std_logic;
    clean : out std_logic_vector(1 downto 0));
end;

architecture rtl of t is
  signal a_n, set : std_logic;
  signal released, fixed, fixed_too : std_logic;
  signal part : std_logic_vector(3 downto 0);
  signal index : integer range 0 to 3;
  constant mode : integer := 1;
  procedure both(signal i : in std_logic; signal o : out std_logic) is
  begin
    o <= i xor b;
  end procedure;
  procedure reg_reset(signal k, r : in std_logic; signal o : out std_logic) is
  begin
    if r = '1' then
      o <= '0';
    elsif rising_edge(k) then
      o <= a;
    end if;
  end procedure;
begin
  process begin  -- VHDLAUDIT: runs once
    once <= a;
    wait;
  end process;

  process begin  -- VHDLAUDIT: waits for levels
    wait until a = '1' and b = '1';
    levels <= rst;
  end process;

  process (clk, a)  -- VHDLAUDIT: changes v on every event
    variable v : std_logic := '0';
  begin
    v := not v;
    if rising_edge(clk) then
      runs <= v;
    end if;
  end process;

  process (clk, a) begin  -- VHDLAUDIT: the edge has no lasting effect
    pulse <= a;
    if rising_edge(clk) then
      pulse <= b;
    end if;
  end process;

  process (clk, rst, b) begin  -- VHDLAUDIT: a register and a latch
    if rising_edge(clk) then
      latched <= a;
    elsif rst = '1' then
      latched <= b;
    end if;
  end process;

  a_n <= not a;
  set <= a_n;
  process (clk, a, set) begin  -- VHDLCLOCK: a and set change in different deltas
    if (a and set) = '1' then
      arst <= '0';
    elsif rising_edge(clk) then
      arst <= b;
    end if;
  end process;

  both(a, call);  -- VHDLSENS: b
  conc <= a xor clk when rising_edge(clk);  -- VHDLCLOCK: the level of the clock
  u0 : entity work.driver port map (a);  -- VHDLAUDIT: two drivers
  u1 : entity work.driver port map (b);
  with a select part(index) <= b when '1', '0' when others;  -- VHDLAUDIT: keeps the other bits

  -- Without a warning
  reg_reset(clk, rst, clean(0));
  process begin
    wait until rising_edge(clk);
    clean(1) <= a;
  end process;
  with a select released <= b when '1', 'Z' when others;
  with mode select fixed <= a when 1, b when others;
  process (a, b) begin
    case mode is
      when 1 => fixed_too <= a;
      when others => fixed_too <= b;
    end case;
  end process;
end;
