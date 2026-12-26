-- DESCRIPTION: Verilator: VHDL signal-valued attributes that are errors
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The attributes that are signals exist for a signal with a static delay, and not for a signal
-- parameter

entity t is end entity;

architecture sim of t is
  signal s, d : bit;
  signal b : boolean;
  signal at : time;

  procedure p(signal x : in bit; signal o : out boolean; constant t : time := 1 ns) is
  begin
    o <= x'stable;
    o <= x'quiet(1 ns);
    if x'delayed = '1' and x'transaction = '1' then
      o <= d'stable(t);
    end if;
    o <= x'last_event > t and x'last_value = '1' and x'active;  -- Functions, so legal
  end procedure;
begin
  process
  begin
    p(s, b);
    b <= s'stable(2 * at);
    wait;
  end process;
end architecture;
