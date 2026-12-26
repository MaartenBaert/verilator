-- DESCRIPTION: Verilator: VHDL statement rules checked before lowering
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity t is
end entity;

architecture a of t is
  type e_t is (p, q, r);
  signal x : bit;
  procedure dup_int(n : integer) is
  begin
    case n is
      when 0 => null;
      when 0 => null;
      when others => null;
    end case;
  end procedure;
  procedure dup_enum(n : e_t) is
  begin
    case n is
      when p => null;
      when p | q => return;
      when others => null;
    end case;
  end procedure;
begin
  (x, x) <= bit_vector'("00");
  process
    variable m : bit;
  begin
    (m, m) := bit_vector'("00");
    wait;
  end process;
end architecture;
