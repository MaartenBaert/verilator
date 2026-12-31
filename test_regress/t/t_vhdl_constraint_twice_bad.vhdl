-- DESCRIPTION: Verilator: VHDL array with an index range that is constrained again
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity t is
end entity;

architecture sim of t is
  type vec_t is array (integer range <>) of bit_vector(3 downto 0);
  subtype idx_t is integer range 0 to 3;
  type rec_t is record
    f : bit_vector(3 downto 0);
    g : bit_vector;
  end record;
  type rec2_t is record
    f : vec_t;
  end record;
  subtype two_t is vec_t(0 to 1);
  signal a : vec_t(0 to 1)(idx_t);
  signal b : vec_t(0 to 1)(3 downto 0);
  signal c : rec_t(f(idx_t), g(idx_t));
  signal d : rec2_t(f(0 to 1)(idx_t));
  signal e : two_t(0 to 1);
begin
end architecture;
