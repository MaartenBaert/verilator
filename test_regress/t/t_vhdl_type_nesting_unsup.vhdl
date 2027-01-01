-- DESCRIPTION: Verilator: VHDL test
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (clk, d : in std_logic;
        q1, q2 : out std_logic);
end entity;

architecture rtl of t is
  type r0 is record x : std_logic; end record;
  type r1 is record x : r0; end record;
  type r2 is record x : r1; end record;
  type r3 is record x : r2; end record;
  type r4 is record x : r3; end record;
  type r5 is record x : r4; end record;
  type r6 is record x : r5; end record;
  type r7 is record x : r6; end record;
  type r8 is record x : r7; end record;
  type r9 is record x : r8; end record;
  type r10 is record x : r9; end record;
  type r11 is record x : r10; end record;
  type r12 is record x : r11; end record;
  type r13 is record x : r12; end record;
  type r14 is record x : r13; end record;
  type r15 is record x : r14; end record;
  type r16 is record x : r15; end record;
  type r17 is record x : r16; end record;
  type r18 is record x : r17; end record;
  type r19 is record x : r18; end record;
  type r20 is record x : r19; end record;
  type r21 is record x : r20; end record;
  type r22 is record x : r21; end record;
  type r23 is record x : r22; end record;
  type r24 is record x : r23; end record;
  type r25 is record x : r24; end record;
  type r26 is record x : r25; end record;
  type r27 is record x : r26; end record;
  type r28 is record x : r27; end record;
  type r29 is record x : r28; end record;
  type r30 is record x : r29; end record;
  type r31 is record x : r30; end record;
  type r32 is record x : r31; end record;
  signal fits : r31;
  signal deep : r32;
begin
  process (clk) begin
    if rising_edge(clk) then
      fits <= fits;
      deep <= deep;
    end if;
  end process;
  q1 <= d;
  q2 <= d;
end architecture;
