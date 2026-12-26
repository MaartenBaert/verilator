-- DESCRIPTION: Verilator: VHDL concurrent procedure calls that take time
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A concurrent procedure call whose body waits or delays is a process that calls the procedure
-- and then waits for the signals of its `in` and `inout` formals (IEEE 1076-2008 11.4)

library ieee;
use ieee.std_logic_1164.all;

package gen_pkg is
  procedure clock(signal c : out std_logic; constant half : time; n : integer := 5);
end package;
package body gen_pkg is
  procedure clock(signal c : out std_logic; constant half : time; n : integer := 5) is
  begin
    for i in 1 to n loop
      c <= '0';
      wait for half;
      c <= '1';
      wait for half;
    end loop;
    wait;
  end procedure;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use work.gen_pkg.all;

entity t is end entity;

architecture sim of t is
  signal c1, c2, d, follow, gated, pulse, limited, once_o : std_logic := '0';
  signal rises : integer := 0;
  type counts_t is array (0 to 6) of integer;
  signal events : counts_t := (others => 0);

  procedure forever(signal o : out std_logic) is
  begin
    loop
      o <= '0';
      wait for 1 ns;
      o <= '1';
      wait for 1 ns;
      if now > 20 ns then
        wait;
      end if;
    end loop;
  end procedure;
  -- The count is a variable of the procedure, which never returns
  procedure count(signal s : in std_logic; signal n : out integer) is
    variable k : integer := 0;
  begin
    loop
      wait on s;
      k := k + 1;
      n <= k;
    end loop;
  end procedure;
  procedure delayed(signal o : out std_logic; signal i : in std_logic; enable : boolean) is
  begin
    if enable then
      o <= i after 2 ns;
    else
      o <= '0';
    end if;
  end procedure;
  procedure stretch(signal i : in std_logic; signal o : out std_logic) is
  begin
    if i = '1' then
      o <= '1';
      wait for 5 ns;  -- The next rise is during this wait, so it is missed
      o <= '0';
    end if;
  end procedure;
  procedure count_rises(signal i : in std_logic; signal n : inout integer) is
  begin
    if i'event and i = '1' then
      n <= n + 1;
    end if;
    wait for 1 ps;
  end procedure;
  procedure timeout(signal i : in std_logic; signal o : out std_logic) is
  begin
    loop
      wait until i = '1' for 5 ns;
      o <= i;
    end loop;
  end procedure;
  procedure once(signal o : out std_logic) is
  begin
    o <= '1';
    wait;
  end procedure;
begin
  forever(d);
  clock(c1, 4 ns);
  labelled : clock(half => 3 ns, c => c2, n => 6);
  delayed(follow, d, true);
  delayed(gated, c1, c2 = '1');  -- An expression, whose signal starts the process too
  gen : for i in 0 to 0 generate
    stretch(c2, pulse);
  end generate;
  blk : block
  begin
    once(once_o);
  end block;
  count_rises(c1, rises);
  timeout(c1, limited);
  count(d, events(0));
  count(c1, events(1));
  count(c2, events(2));
  count(follow, events(3));
  count(gated, events(4));
  count(pulse, events(5));
  count(limited, events(6));

  check : process
  begin
    wait for 100 ns;
    assert once_o = '1' and rises = 5 severity failure;
    assert events = (21, 9, 11, 1, 7, 12, 9) report integer'image(events(0)) & " "
      & integer'image(events(1)) & " " & integer'image(events(2)) & " "
      & integer'image(events(3)) & " " & integer'image(events(4)) & " "
      & integer'image(events(5)) & " " & integer'image(events(6)) severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
