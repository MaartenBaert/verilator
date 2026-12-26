-- DESCRIPTION: Verilator: VHDL waits on signals of packages and other units
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Waits that name a signal of a package by its expanded name, or a signal of an instance

package p is
  signal s : bit;
  signal v : bit_vector(1 downto 0);
  function inv(x : bit) return bit;
end package;
package body p is
  function inv(x : bit) return bit is
  begin
    return not x;
  end function;
end package body;

entity child is end entity;

architecture sim of child is
  signal q : bit;
begin
  process
  begin
    wait for 3 ns;
    q <= not q;
    if now > 20 ns then
      wait;
    end if;
  end process;
end architecture;

entity t is end entity;

architecture sim of t is
  signal done : boolean_vector(0 to 3) := (others => false);
begin
  dut : entity work.child;

  driver : process
  begin
    wait for 5 ns;
    work.p.s <= '1';
    work.p.v <= "10";
    wait for 5 ns;
    work.p.s <= '0';
    work.p.v(0) <= '1';
    wait;
  end process;

  whole : process
  begin
    wait on work.p.s;
    assert now = 5 ns severity failure;
    wait on work.p.s for 2 ns;
    assert now = 7 ns and work.p.s'last_event = 2 ns severity failure;
    done(0) <= true;
    wait;
  end process;
  element : process
  begin
    wait on work.p.v(0);
    assert now = 10 ns severity failure;
    done(1) <= true;
    wait;
  end process;
  condition : process
  begin
    wait until work.p.inv(work.p.s) = '1' for 100 ns;
    assert now = 10 ns severity failure;
    done(2) <= true;
    wait;
  end process;
  external : process
    alias q is <<signal dut.q : bit>>;
  begin
    wait until <<signal dut.q : bit>> = '1' for 100 ns;
    assert now = 3 ns severity failure;
    wait until <<signal dut.q : bit>> = '1' for 4 ns;
    assert now = 7 ns severity failure;
    wait on q;
    assert now = 9 ns and q = '1' severity failure;
    done(3) <= true;
    wait;
  end process;

  check : process
  begin
    wait for 30 ns;
    assert done = (true, true, true, true) severity failure;
    report "*-* All Finished *-*";
    wait;
  end process;
end architecture;
