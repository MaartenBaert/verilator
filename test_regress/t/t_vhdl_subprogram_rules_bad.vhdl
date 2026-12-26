-- DESCRIPTION: Verilator: VHDL rules on subprograms and their calls
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

package pkg is
  function conf(a : integer) return integer;
end package;

package body pkg is
  function conf(b : integer) return integer is
  begin
    return b;
  end function;
end package body;

entity t is
end entity;

architecture a of t is
  signal i : integer := 0;
  signal v : bit_vector(7 downto 0);
  function no_value return integer is
  begin
    return;
  end function;
  procedure a_value is
  begin
    return 1;
  end procedure;
  function waits return integer is
  begin
    wait for 1 ns;
    return 1;
  end function;
  procedure sleeper is
  begin
    wait for 1 ns;
  end procedure;
  function calls_sleeper return integer is
  begin
    sleeper;
    return 1;
  end function;
  function out_param(x : out integer) return integer is
  begin
    return 1;
  end function;
  function var_param(variable x : integer) return integer is
  begin
    return 1;
  end function;
  procedure want_var(variable x : out integer) is
  begin
    x := 1;
  end procedure;
  procedure want_sig(signal x : in bit) is
  begin
    null;
  end procedure;
  procedure reads_out(signal x : out bit) is
  begin
    x <= x;
    assert x'event;
  end procedure;
begin
  want_sig('1');
  process
    variable n : integer := 0;
  begin
    want_var(i);
    want_sig(v(n));
    want_sig(v(i));
    return;
  end process;
end architecture;
