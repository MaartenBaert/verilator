-- DESCRIPTION: Verilator: Comment with an unknown warning
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (clk, en, d : in std_logic; q0 : out std_logic);
end;

architecture a of t is
begin
  -- verilator lint_off VHDLAUDITS
  q0 <= d when en = '1' else clk;
end;
