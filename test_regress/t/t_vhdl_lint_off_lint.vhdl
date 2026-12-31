-- DESCRIPTION: Verilator: Comments that enable a warning again
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (clk, en, d : in std_logic; q0, q1, q2, q3, q4, q5 : out std_logic);
end;

architecture a of t is
begin
  -- verilator lint_off VHDLAUDIT
  process (en, d) begin
    if en = '1' then q0 <= d; end if;
  end process;
  -- verilator lint_on VHDLAUDIT

  /* verilator lint_off VHDLSENS, VHDLAUDIT */
  process (en) begin
    if en = '1' then q1 <= d; end if;
  end process;
  -- verilator lint_on VHDLAUDIT
  process (en) begin
    q2 <= en and d;
  end process;
  -- verilator lint_on VHDLSENS
  process (en, d) begin
    if en = '1' then q3 <= d; end if;
  end process;
  process (en) begin
    q4 <= en and d;
  end process;

  -- The second write on the falling edge has no comment
  process (clk) begin
    if rising_edge(clk) then
      q5 <= d;
    elsif falling_edge(clk) then
      -- verilator lint_off VHDLAUDIT
      q5 <= '0';
      -- verilator lint_on VHDLAUDIT
      q5 <= en;
    end if;
  end process;
end;
