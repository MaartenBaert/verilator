-- DESCRIPTION: Verilator: VHDL attribute specifications that name nothing
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
end entity;

architecture a of t is
  attribute number : integer;
  attribute number of all : signal is 9;
  attribute number of all : component is 9;
  attribute number of others : label is 9;
begin
  process
  begin
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
