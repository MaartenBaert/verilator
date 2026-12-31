-- DESCRIPTION: Verilator: Comments around an entity are not about its architecture
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

-- verilator lint_off VHDLAUDIT, VHDLCLOCK, VHDLUNCHECKED
library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (clk, en, d : in std_logic; q0, q1, q2 : out std_logic);
end;
-- verilator lint_on VHDLAUDIT, VHDLCLOCK, VHDLUNCHECKED

architecture a of t is
  signal x, r, gated : std_logic;
begin
  x <= x xor d;
  q0 <= x;

  r <= d when en = '1' else 'Z';
  r <= not d;
  q1 <= r;

  gated <= clk and en;
  process (gated) begin
    if rising_edge(gated) then q2 <= d; end if;
  end process;
end;
