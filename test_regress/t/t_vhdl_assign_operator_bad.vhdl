-- DESCRIPTION: Verilator: VHDL assignment operator that does not fit the target
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

entity t is
end entity;

architecture a of t is
  type rec_t is record f : integer; end record;
  type pair_t is array (0 to 1) of integer;
  signal s, s2 : integer := 0;
  signal r : rec_t := (f => 0);
  signal v : bit_vector(7 downto 0);
  alias low : bit_vector(3 downto 0) is v(3 downto 0);
  shared variable sh : integer := 0;
  -- Assignments to constants outside a subprogram are t_vhdl_const_from_signal_bad's
  procedure p(signal sig : inout integer; variable var : out integer; val : in integer;
              signal inp : in integer) is
  begin
    sig := 1;
    var <= 1;
    val := 1;
    inp <= 1;
  end procedure;
begin
  sh <= 1;
  process
    variable x : integer := 0;
    variable vv : bit_vector(3 downto 0);
    procedure q is
    begin
      x <= 1;
    end procedure;
  begin
    s := 1;
    r.f := 1;
    v(0) := '1';
    v(7 downto 4) := "0000";
    low := "0000";
    (s, s2) := pair_t'(1, 2);
    x <= 2;
    vv(0) <= '1';
    wait;
  end process;
end architecture;
