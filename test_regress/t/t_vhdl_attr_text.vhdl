-- DESCRIPTION: Verilator: 'value of a static string and the attributes that name an object
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity leaf is
  port (o : out integer);
end entity;

architecture rtl of leaf is
begin
  o <= 5;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (q : out std_logic_vector(3 downto 0));
end entity;

architecture rtl of t is
  type state_t is (idle, run, 'x');
  constant number_c : string := " -42 ";
  constant int_c : integer := integer'value(number_c);
  constant real_c : real := real'value("2.5e1");
  constant time_c : time := time'value("15 ns");
  constant state_c : state_t := state_t'value("RUN");
  constant path_c : string := q'path_name;
  signal wide : std_logic_vector(int_c + 45 downto 0) := "1010";
  signal Mixed : integer := 0;
  signal n : integer;
begin
  u : entity work.leaf port map (o => n);
  process
    -- An `out` parameter cannot be read, but it has a driver
    procedure drive(signal x : out std_logic_vector; old, new_value : in std_logic_vector) is
    begin
      x <= new_value;
      assert x'driving_value = old severity failure;
      wait for 1 ns;
      assert x'driving_value = new_value severity failure;
    end procedure;
  begin
    q <= "0001";
    wait for time_c;
    assert now = 15 ns severity failure;
    assert int_c = -42 and real_c = 25.0 and state_c = run severity failure;
    assert integer'value("1_000") = 1000 severity failure;
    assert state_t'('x') = state_t'val(2) severity failure;
    assert boolean'value("true") and character'value("'a'") = 'a' severity failure;
    assert state_t'value("'x'") = 'x' and wide = "1010" severity failure;
    assert q'driving_value = "0001" severity failure;
    q <= "0110";
    assert q'driving_value = "0001" severity failure;
    wait for 1 ns;
    -- GHDL does not take an element of it
    assert q'driving_value = "0110" and q'driving_value(1) = '1' severity failure;
    assert path_c = ":t:q" and mixed'path_name = ":t:mixed" severity failure;
    assert t'path_name = ":t:" and t'instance_name = ":t(rtl):" severity failure;
    assert Mixed'instance_name = ":t(rtl):mixed" severity failure;
    assert Mixed'simple_name = "mixed" and path_c'simple_name = "path_c" severity failure;
    drive(q, "0110", "1001");
    std.env.finish;
    wait;
  end process;
end architecture;
