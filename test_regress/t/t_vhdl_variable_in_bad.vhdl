-- DESCRIPTION: Verilator: VHDL actual of a variable parameter of mode in that is no variable
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity t is
end entity;

architecture sim of t is
begin
  process
    type color_t is (red, green);
    procedure p(variable x : in color_t) is
    begin
      report color_t'image(x);
    end procedure;
    procedure q(variable x : in integer) is
    begin
      report integer'image(x);
    end procedure;
    function seven return integer is
    begin
      return 7;
    end function;
    variable v : integer := 0;
  begin
    p(red);
    q(seven);
    q(maximum(3, 4));
    q(integer(3.0));
    q(v + 1);
    q(color_t'pos(red));
    wait;
  end process;
end architecture;
