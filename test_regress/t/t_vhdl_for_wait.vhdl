-- DESCRIPTION: Verilator: a for loop that waits runs as a loop, unless it needs a static index
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;

entity t is
end entity t;

architecture sim of t is
  type mem_t is array (natural range <>) of std_logic_vector(7 downto 0);
  constant ROM : mem_t(0 to 3) := (x"11", x"22", x"33", x"44");
  constant V : std_logic_vector(31 downto 0) := x"89abcdef";
  signal clk : std_logic := '0';
  signal d, sum : unsigned(31 downto 0) := (others => '0');
  signal ram : mem_t(0 to 3) := (others => x"00");
  signal b : std_logic_vector(7 downto 0) := x"00";

  function twice(n : natural) return natural is
    variable r : natural := n;
  begin
    if n > 0 then r := r + n; end if;
    return r;
  end function;

  -- Needs a static length
  function ones(n : natural) return natural is
    variable r : std_logic_vector(n downto 0) := (others => '1');
  begin
    return r'length;
  end function;

  -- Needs a static bound, or it is expanded for every value
  function total(n : natural) return natural is
    variable r : natural := 0;
  begin
    for k in 1 to n loop r := r + k; end loop;
    return r;
  end function;
begin
  clk <= not clk after 5 ns when now < 60 us;

  process (clk) begin
    if rising_edge(clk) then sum <= sum + d; end if;
  end process;

  process
    variable n, k : integer := 0;
    variable l : line;

    procedure send(value : natural; signal s : out unsigned(31 downto 0)) is
    begin
      s <= to_unsigned(value, 32);
      wait until rising_edge(clk);
    end procedure;
  begin
    -- One copy of the body, whatever the number of iterations
    for i in 0 to 3999 loop
      d <= to_unsigned(twice(i), 32);
      wait until rising_edge(clk);
      assert i /= 4000 report "looped once" severity failure;
    end loop;
    d <= (others => '0');
    wait for 1 ns;
    assert sum = 15996000 report to_string(to_integer(sum)) severity failure;

    -- Elements, a range attribute, a wait in a procedure, a derived variable
    for i in ROM'reverse_range loop
      ram(i) <= ROM(i);
      k := i + 1;
      send(k, d);
      n := n + k;
      write(l, i);
      write(l, string'(" "));
      write(l, to_hstring(ROM(i)));
      writeline(output, l);
      assert i /= 4 report "wrote once" severity failure;
    end loop;
    wait for 1 ns;
    assert ram = ROM and n = 10 and d = 1 severity failure;

    -- exit and next, a nested loop over the index
    n := 0;
    for i in 10 downto 1 loop
      next when i = 9;
      exit when i = 7;
      for j in 1 to i loop
        wait for 1 ns;
        n := n + j;
      end loop;
    end loop;
    assert n = 55 + 36 severity failure;

    -- The index selects a width, a length, a slice or an image: unrolled
    for i in 0 to 3 loop
      b <= std_logic_vector(resize(to_unsigned(2 ** i, i + 1), 8));
      wait for 1 ns;
      assert to_integer(unsigned(b)) = 2 ** i severity failure;
    end loop;
    for i in 0 to 3 loop
      b <= V(i * 8 + 7 downto i * 8);
      k := i;
      wait for 1 ns;
      case b is
        when x"ef" => assert i = 0 severity failure;
        when others => assert b(k) = V(i * 8 + k) severity failure;
      end case;
      write(l, integer'image(i));
      assert ones(i) = i + 1 and total(i) = i * (i + 1) / 2 severity failure;
    end loop;
    writeline(output, l);
    for c in std_ulogic range '0' to '1' loop
      wait for 1 ns;
      assert c = '0' or c = '1' severity failure;
    end loop;

    -- The body of a static range runs, so the last wait before the test is on clk
    wait for 3 ns;
    for i in 1 to 2 loop
      wait until clk'event;
    end loop;
    assert clk'event severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture sim;
