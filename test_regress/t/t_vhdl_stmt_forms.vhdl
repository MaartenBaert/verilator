-- DESCRIPTION: Verilator: severity expressions and textio writes
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use std.textio.all;

entity t is
end entity;

architecture a of t is
  signal v : std_logic_vector(10 downto 0) := "10100101111";
  file f : text open write_mode is "obj_vlt/t_vhdl_stmt_forms/data.txt";

  impure function bang (n : integer) return severity_level is
  begin
    if 10 / n > 2 then
      return error;
    else
      return warning;
    end if;
  end function;

  procedure say (sev : severity_level) is
  begin
    report "said" severity sev;
  end procedure;
begin
  process
    variable l : line;
    variable n : integer := 0;
    constant lev : severity_level := note;
    variable sv : severity_level := note;
  begin
    wait for 1 ns;
    assert now = 1 ns severity bang(0);
    report "level " & "constant" severity lev;
    say(note);
    say(warning);
    if now > 0 ns then
      sv := warning;
    end if;
    assert false report "run-time level" severity sv;
    write(output, "hello ");
    write(output, "world" & LF);
    hwrite(l, v);
    write(l, ' ');
    owrite(l, v);
    write(l, ' ');
    hwrite(l, v(7 downto 0), right, 4);
    write(l, ' ');
    owrite(l, v(5 downto 0), left, 4);
    write(l, '|');
    swrite(l, "s");
    writeline(output, l);
    write(f, "in the file");
    write(l, string'("second"));
    writeline(f, l);
    wait for 2 ns;
    report "All Finished";
    std.env.finish;
  end process;
end architecture;
