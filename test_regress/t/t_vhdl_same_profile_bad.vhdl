-- DESCRIPTION: Verilator: functions for std_logic_vector and std_ulogic_vector, which are one type since VHDL-2008
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is
  port (a : in std_logic_vector(3 downto 0); y : out std_logic);
end entity t;

architecture rtl of t is
  function first (v : std_logic_vector) return std_logic is
  begin
    return v(v'left);
  end function first;
  function first (v : std_ulogic_vector) return std_logic is
  begin
    return v(v'left);
  end function first;
begin
  y <= first(a);
end architecture rtl;
