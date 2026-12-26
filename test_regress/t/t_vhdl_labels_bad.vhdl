-- DESCRIPTION: Verilator: VHDL labels and end names
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

package pkg is
  type rec_t is record f : integer; end record other_t;
  type dist_t is range 0 to 100 units um; mm = 1000 um; end units other_t;
  component c is end component other_c;
end package;

entity sub is
  generic (g : integer := 0);
end entity;

architecture a of sub is
begin
end architecture;

entity t is
end entity;

architecture a of t is
  signal b : boolean;
begin
  blk : block is begin end block other;
  gen : for k in 0 to 1 generate end generate other;
  proc : process
  begin
    lbl : if b then null; end if other;
    if b then null; end if lbl2;
    cas : case b is when others => null; end case other;
    lop : for k in 0 to 1 loop null; end loop other;
    loop exit; end loop lop2;
    wait;
  end process other;
  process
  begin
    wait;
  end process p;
  block is begin end block;
  for k in 0 to 1 generate end generate;
  if true generate end generate;
  case 1 generate when others => end generate;
  entity work.sub;
  inst : entity work.sub generic map (g => 1, g => 2);
end architecture;
