-- DESCRIPTION: Verilator: VHDL subtype name as the constraint of an element that is no array
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity t is
end entity;

architecture sim of t is
  type vec_t is array (integer range <>) of character;
  subtype idx_t is integer range 0 to 5;
  type list_t is array (integer range <>) of bit_vector;
  type col_t is (red, green);
  type grid_t is array (integer range <>, boolean range <>) of bit_vector;
  type box_t is record
    g : grid_t;
  end record;
  constant k : integer := 3;
  signal s : vec_t(0 to 1)(idx_t);
  signal a : list_t(0 to 1)(k);
  signal b : list_t(0 to 1)(nowhere);
  signal c : list_t(0 to 1)(work.nowhere.idx_t);
  signal d : list_t(0 to 1)(col_t);
  signal e : list_t(0 to 1)(idx_t)(idx_t);
  signal f : box_t(g(idx_t, idx_t));
  signal g : box_t(g(idx_t, boolean)(boolean));
  signal h : box_t(g(idx_t, boolean)(idx_t)(idx_t));
begin
end architecture;
