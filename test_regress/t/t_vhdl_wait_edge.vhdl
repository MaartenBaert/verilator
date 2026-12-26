-- DESCRIPTION: Verilator: VHDL waits that end at the time of a clock edge
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A process whose `wait for` ends at the time of a clock edge resumes after the update of the
-- clock (IEEE 1076-2008 14.7.5.3), so it waits for the next edge, but reads the registers as they
-- were before this one

entity t is end entity;

architecture sim of t is
  signal clk, late_clk, proc_clk, late : bit := '0';
  signal q, late_q, proc_q : integer := 0;
  signal valid : boolean := false;
  signal done : boolean_vector(0 to 3) := (others => false);
begin
  -- Scheduled before the wait that ends at the same time
  clk <= not clk after 2 ns when now < 60 ns;

  -- Rises at 10 ns and 20 ns, scheduled after that wait
  delayed_clk : process
  begin
    wait for 9 ns;
    late_clk <= '1' after 1 ns, '0' after 5 ns, '1' after 11 ns;
    wait;
  end process;
  -- The edge of a clock that a process drives is a delta after that process resumed
  driven_clk : process
  begin
    wait for 10 ns;
    proc_clk <= '1';
    wait for 5 ns;
    proc_clk <= '0';
    wait for 5 ns;
    proc_clk <= '1';
    wait;
  end process;

  registers : process (clk, late_clk, proc_clk)
  begin
    if clk'event and clk = '1' then
      q <= q + 1;
    end if;
    if late_clk'event and late_clk = '1' then
      late_q <= late_q + 1;
    end if;
    if proc_clk'event and proc_clk = '1' then
      proc_q <= proc_q + 1;
    end if;
  end process;

  p_clk : process
  begin
    wait for 10 ns;
    valid <= true;
    assert clk = '1' and q = 2 severity failure;
    wait until clk'event and clk = '1';
    assert now = 14 ns and valid and q = 3 severity failure;
    valid <= false;
    done(0) <= true;
    wait;
  end process;
  p_late : process
  begin
    wait for 10 ns;
    assert late_clk = '1' and late_q = 0 severity failure;
    wait until late_clk = '1';
    assert now = 20 ns and late_q = 1 severity failure;
    done(1) <= true;
    wait;
  end process;
  p_proc : process
  begin
    wait for 10 ns;
    assert proc_clk = '0' and proc_q = 0 severity failure;
    wait until proc_clk = '1';
    assert now = 10 ns and proc_q = 0 severity failure;
    wait until proc_clk = '1';
    assert now = 20 ns and proc_q = 1 severity failure;
    done(2) <= true;
    wait;
  end process;
  p_timeout : process
  begin
    wait on late for 10 ns;
    assert late_clk = '1' and late_q = 0 severity failure;
    wait on late_clk;
    assert now = 14 ns and late_q = 1 severity failure;
    done(3) <= true;
    wait;
  end process;

  finish : process
  begin
    wait for 50 ns;
    assert done = (true, true, true, true) severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
