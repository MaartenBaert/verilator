-- DESCRIPTION: Verilator: an error between comments translate_off tells how to leave it out
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
-- synthesis translate_off
library vendor;
use vendor.models.all;
-- synthesis translate_on

entity t is
  port (a : in std_logic; o : out std_logic);
end entity t;

architecture rtl of t is
begin
  o <= not a;
end architecture rtl;

library ieee;
use ieee.std_logic_1164.all;
use vendor.outside.all;

entity other is
end entity other;
