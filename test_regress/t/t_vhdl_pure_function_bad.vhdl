-- DESCRIPTION: Verilator: VHDL pure function that is not pure
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity t is
end entity;

architecture a of t is
  signal s : integer := 0;
  shared variable sh : integer := 0;
  impure function imp return integer is
  begin
    return s;
  end function;
  function reads_signal return integer is
  begin
    return s;
  end function;
  function reads_shared return integer is
  begin
    return sh;
  end function;
  function assigns return integer is
  begin
    sh := 1;
    return 1;
  end function;
  function initializes return integer is
    constant c : integer := s;
  begin
    return c;
  end function;
  function calls return integer is
  begin
    return imp;
  end function;
begin
  process
    variable local : integer := 0;
    function reads_variable return integer is
    begin
      return local;
    end function;
  begin
    wait;
  end process;
end architecture;
