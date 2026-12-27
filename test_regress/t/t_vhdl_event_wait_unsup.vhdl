-- DESCRIPTION: Verilator: VHDL 'event that no wait determines
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity t is end;
architecture a of t is
  signal x, y : std_logic := '0';
begin
  process begin  -- one timed wait
    wait for 1 ns;
    assert x'event;
  end process;
  process begin  -- several waits, one of them timed
    wait on x;
    wait for 1 ns;
    assert x'event;
  end process;
  process begin  -- a timed wait on one branch
    wait on x;
    if y = '1' then
      wait for 1 ns;
    end if;
    assert x'event;
  end process;
  process begin  -- an exit that leaves a timed wait behind it
    loop
      wait on x;
      if y = '1' then
        wait for 2 ns;
        exit;
      end if;
    end loop;
    assert x'event;
    wait on x;
  end process;
  process begin  -- one wait on another signal
    wait until y = '1';
    assert x'event;
  end process;
end;
