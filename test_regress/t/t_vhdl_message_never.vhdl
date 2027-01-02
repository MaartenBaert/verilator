-- DESCRIPTION: Verilator: VHDL messages that can never appear leave a process combinational
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package pack is
  type table_t is array (0 to 5) of natural;
  constant TABLE : table_t := (1, 2, 3, 4, 5, 6);
  constant OKAY : boolean := TABLE(5) = 6;
  function checked(x : unsigned; k : natural) return unsigned;
  function outer(x : unsigned) return unsigned;
  procedure put(signal q : out unsigned; x : unsigned; k : natural);
end package;

package body pack is
  function checked(x : unsigned; k : natural) return unsigned is
  begin
    assert x'length = 16 report "checked: length" severity failure;
    assert k < 4 report "checked: " & integer'image(k) severity error;
    return x + k;
  end function;
  function outer(x : unsigned) return unsigned is
  begin
    return checked(checked(x, 3) - 3, 1);
  end function;
  procedure put(signal q : out unsigned; x : unsigned; k : natural) is
  begin
    if k >= x'length then
      report "put" severity failure;
    end if;
    q <= checked(x, k) - 2;
  end procedure;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.pack.all;

entity never is
  generic (N : natural);
  port (a : in unsigned(15 downto 0); ok : out boolean);
end entity;

architecture rtl of never is
  type results_t is array (1 to 11) of unsigned(15 downto 0);
  signal results : results_t;
begin
  p1 : process (all)
  begin
    assert N < a'length and a'left = 15 report "length" severity failure;
    results(1) <= a + 1;
  end process;
  p2 : process (all)
  begin
    if N > 9 then
      report "branch" severity failure;
    end if;
    results(2) <= a + 1;
  end process;
  p3 : process (all)
  begin
    results(3) <= checked(a, 1);
  end process;
  p4 : process (all)
  begin
    results(4) <= outer(a);
  end process;
  p5 : process (all)
  begin
    put(results(5), a, N);
  end process;
  p6 : process (all)
    variable s : unsigned(15 downto 0);
  begin
    s := a + 1;
    for i in 0 to 5 loop
      assert i < 6 and TABLE(i) > 0 report "loop" severity failure;
      s := s + TABLE(i) - TABLE(i);
    end loop;
    results(6) <= s;
  end process;
  p7 : process (all)
    variable k : integer;
  begin
    k := 0;
    for i in 1 to 4 loop
      k := k + i;
    end loop;
    assert k = 10 report "variable" severity error;
    if k /= 10 then
      std.env.stop;
    end if;
    results(7) <= a + k - 9;
  end process;
  p8 : process (all)
    variable ok : boolean;
  begin
    ok := N < 9;
    assert ok report "flag" severity failure;
    results(8) <= a + 1;
  end process;
  p9 : process (all)
  begin
    results(9) <= a + 1;
    -- pragma translate_off
    assert not is_x(std_logic_vector(a)) and OKAY report "off" severity failure;
    -- pragma translate_on
  end process;
  p10 : process (all)
  begin
    assert N = 3 report "never built: " & integer'image(to_integer(a)) severity error;
    results(10) <= a + 1;
  end process;
  p11 : process (all)
    variable k : integer;
    variable odd : boolean;
  begin
    k := N;
    odd := a(0) = '1';
    assert k < 9 or odd report "part" severity failure;
    if not (k < 9) and (odd or a(1) = '1') then
      report "part" severity failure;
    end if;
    results(11) <= a + k - 2;
  end process;
  -- None of these has a message that can appear
  c : process (all)
  begin
    ok <= true;
    for i in results_t'range loop
      if results(i) /= a + 1 then
        ok <= false;
      end if;
    end loop;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.pack.all;

entity t is
end entity;

architecture sim of t is
  signal a : unsigned(15 downto 0) := x"0000";
  signal ok : boolean;
  signal b, c, d, e, f, g, h : unsigned(15 downto 0);
  signal k : natural := 1;
  signal go : std_logic_vector(1 to 6) := (others => '0');
begin
  u : entity work.never generic map (N => 3) port map (a => a, ok => ok);

  -- These have a message that appears, which a condition that looks constant must not hide
  m1 : process (all)
  begin
    b <= checked(a, k);
  end process;
  m2 : process (go(1))
    variable n : integer;
    impure function change return boolean is
    begin
      n := n + 1;
      return true;
    end function;
  begin
    n := 3;
    assert change and n = 3 report "changed by a call to " & integer'image(n);
    c <= (others => go(1));
  end process;
  m3 : process (go(2))
    variable n : integer;
  begin
    n := 3;
    if go(2) = '1' then
      n := 4;
    end if;
    assert n = 3 report "changed in a branch";
    d <= (others => go(2));
  end process;
  m4 : process (go(3))
    impure function says(x : boolean) return boolean is
    begin
      if go(3) = '1' then
        report "a call in the condition";
      end if;
      return x;
    end function;
  begin
    assert says(true) report "never";
    e <= (others => go(3));
  end process;
  m5 : process (go(4))
    variable n : integer;
  begin
    n := 0;
    for i in 1 to 9 loop
      exit when i > 3 and go(4) = '1';
      n := i;
    end loop;
    assert n = 9 report "left the loop at " & integer'image(n);
    f <= (others => go(4));
  end process;
  m6 : process (go(5))
    variable n : integer := 0;
  begin
    assert n < 1 report "kept from the run before";
    n := n + 1;
    g <= (others => go(5));
  end process;
  m7 : process (go(6))
  begin
    if go(6) = '1' then
      assert TABLE(2) = 4 report "always wrong" severity error;
    end if;
    h <= (others => go(6));
  end process;

  process
  begin
    for i in 1 to 5 loop
      a <= a + 1234;
      wait for 1 ns;
      assert ok report "wrong result" severity failure;
    end loop;
    k <= 5;
    wait for 1 ns;
    k <= 2;
    for i in go'range loop
      wait for 1 ns;
      go(i) <= '1';
    end loop;
    wait for 1 ns;
    report "done";
    std.env.finish;
  end process;
end architecture;
