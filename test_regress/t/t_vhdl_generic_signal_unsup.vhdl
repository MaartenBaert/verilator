-- DESCRIPTION: Verilator: a generic cannot depend on a signal
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package pk is
  signal s : integer := 3;
end package;

use work.pk.all;

entity t is
  generic (g : integer := s);
end entity;

architecture rtl of t is
begin
end architecture;
