-- DESCRIPTION: Verilator: file parameters, deallocate and tee of std.textio
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

use std.textio.all;

entity t is
end entity;

architecture a of t is
  impure function at_end(file f : text) return boolean is
  begin
    return endfile(f);
  end function;

  procedure put(file f : text; s : string) is
    variable l : line;
  begin
    write(l, s);
    writeline(f, l);
  end procedure;

  procedure get(file f : text; variable n : out integer) is
    variable l : line;
  begin
    readline(f, l);
    read(l, n);
  end procedure;
begin
  process
    file f : text;
    variable l : line;
    variable n : integer;
  begin
    file_open(f, "obj_vlt/t_vhdl_textio_formal/data.txt", write_mode);
    put(f, "17");
    write(l, string'("gone"));
    deallocate(l);
    write(l, string'("23"));
    tee(f, l);
    file_close(f);
    file_open(f, "obj_vlt/t_vhdl_textio_formal/data.txt", read_mode);
    assert not at_end(f) severity failure;
    get(f, n);
    assert n = 17 severity failure;
    get(f, n);
    assert n = 23 severity failure;
    assert at_end(f) severity failure;
    wait;
  end process;
end architecture;
