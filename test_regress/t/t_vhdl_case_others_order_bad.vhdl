-- DESCRIPTION: Verilator: VHDL others that is not the last case alternative
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity t is
end entity;

architecture a of t is
  signal i : integer := 0;
begin
  process
  begin
    case i is
      when others => null;
      when 0 => null;
    end case;
    wait;
  end process;
end architecture;
