-- DESCRIPTION: Verilator: write of a text with the image of values that only the run knows
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;

entity t is
end entity t;

architecture sim of t is
  type state is (idle, running);
  constant tiny : real := 1.0e-320;  -- Less than a normal double
begin
  process
    variable l : line;
    variable n : integer := 0;
    variable s : state := idle;
    variable b : std_logic := '0';
    variable v : std_logic_vector(3 downto 0);
    variable r : real;
  begin
    for i in 1 to 3 loop
      wait for 1 ns;
      n := 50 - 30 * i;
      s := running when n > 0 else idle;
      b := not b;
      v := std_logic_vector(to_signed(i - 3, 4));
      r := real(n) * 0.5;
      write(l, integer'image(n));
      write(l, string'(" "));
      write(l, "n=" & integer'image(n) & ", 100% " & state'image(s));
      write(l, string'(" b=" & std_logic'image(b) & boolean'image(n > 0)), right, 16);
      write(l, integer'image(n), left, 6);
      write(l, to_string(n), right, 5);
      write(l, "|" & to_string(v) & "|" & to_hstring(v) & "|" & real'image(r));
      writeline(output, l);
      write(output, "at " & time'image(now) & " " & integer'image(n) & LF);
      report string'("n=" & integer'image(n)) & "!";
    end loop;
    assert tiny < 1.0e-300 report "%Error: tiny" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture sim;
