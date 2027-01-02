-- DESCRIPTION: Verilator: VHDL messages of combinational logic appear when they are new
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2027 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;

package pack is
  function checked(x : unsigned) return unsigned;
  procedure tell(x : unsigned);
end package;

package body pack is
  function checked(x : unsigned) return unsigned is
  begin
    assert x < 100 report "checked: " & integer'image(to_integer(x)) severity warning;
    return x + 1;
  end function;
  procedure tell(x : unsigned) is
    variable l : line;
  begin
    if x > 50 then
      write(l, string'("tell: "));
      write(l, to_integer(x), right, 4);
      writeline(output, l);
    end if;
  end procedure;
end package body;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;
use work.pack.all;

-- The process reads x and y, and the messages only depend on x
entity unit is
  generic (N : natural);
  port (x, y : in unsigned(7 downto 0); q : out unsigned(7 downto 0));
end entity;

architecture rtl of unit is
  signal c : std_logic_vector(7 downto 0);
begin
  q <= unsigned(c);
  g0 : if N = 0 generate
    p : process (all)
    begin
      assert x < 20 report "constant text" severity error;
      if x > 30 and x < 60 then
        report "text " & integer'image(to_integer(x));
      end if;
      c <= std_logic_vector(x xor y);
    end process;
  end generate;
  g1 : if N = 1 generate
    -- The number of iterations is only known at run time
    p : process (all)
      variable n : natural;
    begin
      n := 0;
      for i in 0 to to_integer(x(3 downto 0)) loop
        if x(i mod 8) = '1' then
          report "bit " & integer'image(i mod 8);
          n := n + 1;
        end if;
      end loop;
      c <= std_logic_vector(y + n);
    end process;
  end generate;
  g2 : if N = 2 generate
    p : process (all)
    begin
      tell(x);
      c <= std_logic_vector(checked(x) + y);
    end process;
  end generate;
  g3 : if N = 3 generate
    -- A latch
    p : process (all)
    begin
      if y(0) = '1' then
        c <= std_logic_vector(x);
      else
        assert x /= 3 report "closed, at " & time'image(now) & " " & real'image(real(to_integer(x)));
      end if;
    end process;
  end generate;
  g4 : if N = 4 generate
    -- Two lines, one of which a loop makes
    p : process (all)
      variable l : line;
    begin
      for i in 0 to 2 loop
        write(l, to_integer(x) + i);
        write(l, ' ');
      end loop;
      if x > 0 then
        writeline(output, l);
        write(l, string'("always the same"));
        writeline(output, l);
      end if;
      deallocate(l);
      c <= std_logic_vector(x + y);
    end process;
  end generate;
  g5 : if N = 5 generate
    -- Only the message reads what the process drives: no combinational loop
    p : process (all)
    begin
      c <= std_logic_vector(x + 1);
      if unsigned(c) = 33 then
        report "own output " & integer'image(to_integer(unsigned(c)));
      end if;
    end process;
  end generate;
  g6 : if N = 6 generate
    -- A process without a name
    c <= std_logic_vector(checked(x) + y);
  end generate;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.pack.all;

entity t is
end entity;

architecture sim of t is
  type values_t is array (natural range <>) of unsigned(7 downto 0);
  signal x, q : values_t(0 to 6) := (others => x"00");
  signal second, y : unsigned(7 downto 0) := x"00";
  signal q5 : unsigned(7 downto 0);
  signal stop : boolean := false;
  signal stopped : boolean;
begin
  g : for i in x'range generate
    u : entity work.unit generic map (N => i) port map (x => x(i), y => y, q => q(i));
  end generate;
  -- Another instance, whose messages are its own
  u5 : entity work.unit generic map (N => 0) port map (x => second, y => y, q => q5);

  -- This runs once
  process (all)
  begin
    report "start";
  end process;

  process (all)
  begin
    stopped <= stop;
    if stop then
      report "the end is near";
      std.env.finish;
    end if;
  end process;

  process
    procedure check(i : natural; value : natural) is
    begin
      x(i) <= to_unsigned(value, 8);
      wait for 1 ns;
      -- Another input, which makes nothing new
      y <= y + 2;
      wait for 1 ns;
    end procedure;
    type list_t is array (natural range <>) of natural;
    constant LIST : list_t := (10, 20, 31, 32, 32, 70, 33, 5, 20, 105, 106, 3, 7, 6, 15, 0, 0);
  begin
    wait for 1 ns;
    for i in x'range loop
      report "unit " & integer'image(i);
      for k in LIST'range loop
        check(i, LIST(k));
      end loop;
    end loop;
    report "second instance";
    x(0) <= to_unsigned(31, 8);
    wait for 1 ns;
    second <= to_unsigned(31, 8);
    wait for 1 ns;
    x(0) <= to_unsigned(0, 8);
    wait for 1 ns;
    second <= to_unsigned(0, 8);
    wait for 1 ns;
    y <= x"01";
    x(3) <= x"2a";
    wait for 1 ns;
    assert q(3) = x"2a" report "wrong latch" severity failure;
    y <= x"00";
    wait for 1 ns;
    x(3) <= x"03";
    wait for 1 ns;
    assert q(3) = x"2a" and q(2) = 1 and q(0) = 0 report "wrong value" severity failure;
    stop <= true;
    wait for 1 ns;
    report "never" severity failure;
  end process;
end architecture;
