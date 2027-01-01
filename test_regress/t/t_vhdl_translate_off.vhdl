-- DESCRIPTION: Verilator: comments translate_off, which only --vhdl-skip-translate-off follows
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
-- synthesis translate_off
use std.textio.all;
-- synthesis translate_on

entity t is
  port (o : out std_logic_vector(12 downto 0));
end entity t;

architecture rtl of t is
  constant simulated : boolean := false
-- pragma translate_off
-- RTL_SYNTHESIS OFF
    or true
-- RTL_SYNTHESIS ON
-- pragma translate_on
  ;
begin
  -- synthesis translate_off
  o(0) <= '1';
  -- synthesis translate_on
  --synopsys  Translate_Off
  o(1) <= '1';
  --synopsys  translate_on
  -- pragma synthesis_off
  o(2) <= '1';
  -- pragma synthesis_on
  /* synopsys synthesis_off */ o(3) <= '1'; /* synopsys synthesis_on */
  -- rtl_synthesis off
  o(4) <= '1';
  -- rtl_synthesis on
  o(5) <= '1' when simulated else '0';

  -- The inner region does not end the outer one
  -- synthesis translate_off
  -- synopsys translate_off
  o(6) <= '1';
  -- synopsys translate_on
  o(7) <= '1';
  -- synthesis translate_on

  -- These are no such comments
  -- foo translate_off
  o(8) <= '1';
  -- translate_off
  o(9) <= '1';
  -- The comment synthesis translate_off is above
  o(10) <= '1';
  -- synthesis translate_off: not here
  o(11) <= '1';
  -- synthesis off
  o(12) <= '1';
end architecture rtl;
