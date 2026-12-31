-- DESCRIPTION: Verilator: -G with a value outside the subtype of a generic of the VHDL top
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
  generic (
    n : positive := 1;
    small : integer range 0 to 3 := 0;
    v : bit_vector(3 downto 0) := "0000";
    b : boolean := false;
    r : real := 0.0
  );
end entity t;

architecture rtl of t is
begin
end architecture rtl;
