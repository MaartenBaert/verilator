-- DESCRIPTION: Verilator: reals, times in a unit and enumerations as report text
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is end entity;

architecture rtl of t is
  type color_t is (red, green);
  alias fixed is to_string [real, natural return string];
  alias digits is to_string [integer return string];
  constant text_c : string := real'image(2.5) & " " & to_string(1.625, 3) & " "
                              & to_string(0.75, "%6.3f") & " " & to_string(1500 ps, ns);
  signal r : real := 1.5;
  signal n : integer := 7;
  signal c : color_t := green;
begin
  process
  begin
    assert text_c = "2.5 1.625  0.750 1.5 ns" severity failure;
    wait for 1500 ps;
    report "image " & real'image(r) & " and " & to_string(r) & " and " & to_string(r, 0);
    report "digits " & to_string(r * 1.25, 3) & " " & fixed(-r, 1) & " " & digits(n);
    report "format " & to_string(r, "%8.3f") & "|" & to_string(r, "%-6.1f") & "|"
      & to_string(r, "%e") & "|" & to_string(r, "%g");
    report "time " & to_string(now, ns) & ", " & to_string(now, ps) & ", " & to_string(now, us);
    report "color " & to_string(c);
    std.env.finish;
    wait;
  end process;
end architecture;
