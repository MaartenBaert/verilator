-- DESCRIPTION: Verilator: a Verilog module cannot give a generic a value
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity sub is
  generic (
    fits : natural := 1;
    Width : positive
  );
  port (
    a : in bit;
    q : out bit
  );
end entity sub;

architecture rtl of sub is
begin
  q <= a;
end architecture rtl;
