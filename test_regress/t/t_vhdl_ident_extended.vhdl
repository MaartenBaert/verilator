-- DESCRIPTION: Verilator: VHDL extended identifiers for all kinds of names in the model
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

package \P-k\ is
  signal \sig.nal\ : integer := 3;
  type rec_t is record
    \f 1\, f1 : bit;
  end record;
  type state_t is (\idle-\, \run-\);
  function \f+\(\a-\ : integer) return integer;
end package;

package body \P-k\ is
  function \f+\(\a-\ : integer) return integer is
    variable \v-\ : integer := 0;
  begin
    for \i-\ in 1 to \a-\ loop
      \v-\ := \v-\ + \i-\;
    end loop;
    return \v-\;
  end function;
end package body;

use work.\P-k\.all;

entity \Sub-1\ is
  generic (\g-\ : integer := 1);
  port (\clk/\ : in bit; \Out\ : out integer; \out\ : out integer; out_1 : out integer);
end entity;

architecture \r-\ of \Sub-1\ is
  signal \a\\b\ : integer := 0;
  signal \r.\ : rec_t;
  signal state : state_t;
begin
  \p-\ : process (\clk/\)
    variable \n-\ : integer := 0;
  begin
    if rising_edge(\clk/\) then
      \n-\ := \n-\ + \f+\(\g-\);
      \a\\b\ <= \n-\;
      \r.\.\f 1\ <= not \r.\.\f 1\;
      state <= \run-\;
    end if;
  end process;
  \Out\ <= \a\\b\ when \r.\.\f 1\ = '1' and state = \run-\ else 0;
  \out\ <= \g-\;
  \g*\ : for \k-\ in 0 to 0 generate
    signal \s-\ : integer;
  begin
    \s-\ <= \sig.nal\;
    out_1 <= \s-\;
  end generate;
end architecture;

entity t is
end entity;

architecture sim of t is
  signal \c/\ : bit;
  signal \A\, a, b, c, d, e : integer;
begin
  \u-1\ : entity work.\Sub-1\ port map (\c/\, \A\, a, b);
  u_2 : entity work.\Sub-1\(\r-\) generic map (\g-\ => 4) port map (\clk/\ => \c/\, \Out\ => c, \out\ => d, out_1 => e);
  process
  begin
    wait for 1 ns;
    \c/\ <= '1';
    wait for 1 ns;
    assert \A\ = 1 and a = 1 and b = 3 severity failure;
    assert c = 10 and d = 4 and e = 3 severity failure;
    assert <<signal .t.\u-1\.\a\\b\ : integer>> = 1 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
