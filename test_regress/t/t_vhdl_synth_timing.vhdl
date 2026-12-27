-- DESCRIPTION: Verilator: VHDL simulated as synthesized, and warnings where that differs
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity ff is
  port (clk : in std_logic; d : in unsigned(3 downto 0); q : out unsigned(3 downto 0));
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
use ieee.numeric_std.all;

entity t is
  port (
    clk, rst, en : in std_logic;
    a, b : in unsigned(3 downto 0);
    missing, missing_rst, copied, instance, own, clean : out unsigned(3 downto 0));
end;

architecture rtl of t is
  signal clk_p, clk_c, clk_g, clk_d : std_logic := '0';
  signal q, q_own, latched, driven, gated, divided, arst_q, level : unsigned(3 downto 0) := "0000";
  signal arst : std_logic;
  impure function hidden return unsigned is
  begin
    return b;
  end;
  signal from_function : unsigned(3 downto 0);
begin
  -- Complete in every way, so without a warning
  process (clk, rst) begin
    if rst = '1' then
      q <= "0000";
    elsif rising_edge(clk) then
      q <= a;
    end if;
  end process;
  process (q, b)
    variable v : unsigned(3 downto 0);
  begin
    v := q xor b;
    clean <= v;
  end process;

  process (a) begin  -- VHDLSENS: b
    missing <= a xor b;
  end process;
  process (clk) begin  -- VHDLSENS: rst
    if rst = '1' then
      missing_rst <= "0101";
    elsif rising_edge(clk) then
      missing_rst <= a;
    end if;
  end process;
  process (clk) begin  -- VHDLSENS: q, which the process cannot be made sensitive to
    driven <= driven + 1;
  end process;
  from_function <= hidden;  -- VHDLSENS: b

  process (clk) begin
    clk_p <= clk;
  end process;
  process (clk_p) begin  -- VHDLCLOCK: q is of clk
    if rising_edge(clk_p) then
      copied <= q;
    end if;
  end process;
  process (clk_p) begin  -- The same clock as copied
    if rising_edge(clk_p) then
      own <= q_own;
    end if;
  end process;
  process (clk_p) begin
    if rising_edge(clk_p) then
      q_own <= q_own + 1;
    end if;
  end process;

  clk_c <= clk;
  u : entity work.ff port map (clk_c, q, instance);  -- VHDLCLOCK in ff
  v : entity work.ff port map (clk, q, level);

  clk_g <= clk and en;  -- VHDLCLOCK: may glitch
  process (clk_g) begin
    if rising_edge(clk_g) then
      gated <= gated + 1;
    end if;
  end process;

  process (clk) begin
    if rising_edge(clk) then
      clk_d <= not clk_d;
    end if;
  end process;
  process (clk_d)
    variable v : unsigned(3 downto 0);
  begin  -- VHDLCLOCK: q is of clk
    if rising_edge(clk_d) then
      v := q;
      divided <= v;
    end if;
  end process;

  arst <= q(0) and clean(1);  -- VHDLCLOCK: may pulse
  process (clk, arst) begin
    if arst = '1' then
      arst_q <= "0000";
    elsif rising_edge(clk) then
      arst_q <= a;
    end if;
  end process;

  process (en, a) begin  -- VHDLAUDIT: latch
    if en = '1' then
      latched <= a;
    end if;
  end process;
end;
