-- DESCRIPTION: Verilator: instances and assertions with words of PSL as names
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package helpers is
  function nexttime (n : integer) return boolean;
end package helpers;

package body helpers is
  function nexttime (n : integer) return boolean is
  begin
    return n /= 0;
  end function nexttime;
end package body helpers;

entity property is
  generic (g : bit := '1');
  port (q : out bit);
end entity property;

architecture rtl of property is
begin
  q <= g;
end architecture rtl;

entity cover is
  port (q : out bit);
end entity cover;

architecture rtl of cover is
begin
  q <= '1';
end architecture rtl;

entity assume is
end entity assume;

architecture rtl of assume is
begin
  check : process
  begin
    wait for 2 ns;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture rtl;

entity t is
end entity t;

architecture sim of t is
  component property is
    generic (g : bit := '1');
    port (q : out bit);
  end component;
  component cover is
    port (q : out bit);
  end component;
  component assume is
  end component;
  signal always, never, strong : bit;
  constant letter : string := "a";
  signal q : bit_vector(7 downto 0);
  procedure restrict (signal x : out bit) is
  begin
    x <= '1';
  end procedure restrict;
  function stable (x : bit) return boolean is
  begin
    assert false report "stable is called";
    return x = '0';
  end function stable;
begin
  u0 : property port map (q(0));
  u1 : property generic map (g => '1') port map (q(1));
  sequence : entity work.property port map (q(2));
  default : component property port map (q(3));
  u4 : cover port map (q => q(4));
  vunit : cover port map (q(5));
  fairness : restrict(q(6));
  u7 : assume;
  always <= '1';
  strong <= always;
  q(7) <= strong;
  assert always = '1' report "always" severity note;
  assert never = '1' report "never" severity note;
  assert not stable(never) severity note;
  assert "-" > letter report "minus" severity note;
  assert not work.helpers.nexttime(1) report "nexttime" severity note;
  check : process
  begin
    wait for 1 ns;
    assert q = "11111111" severity failure;
    wait;
  end process check;
end architecture sim;
