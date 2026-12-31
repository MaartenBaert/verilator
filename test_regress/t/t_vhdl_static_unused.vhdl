-- DESCRIPTION: Verilator: VHDL static values that are wrong only where they are not used
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity leaf is
  generic (
    width : integer;
    factor : real;
    unused : integer := 5 sec / 1 ns;  -- Every instance gives a value
    unused_real : real := 1.0 / 0.0
  );
  port (
    clk : in std_logic;
    enable : in boolean;
    data : in std_logic_vector(width - 1 downto 0);
    from_function, from_process, from_clock : out integer;
    from_choice, from_real : out real
  );
end;

architecture test of leaf is
  function limit(n : integer) return integer is
  begin
    if n < 31 then
      return 2 ** n - 1;
    else
      return integer'high;
    end if;
  end;
  constant HIGHEST : integer := limit(width);
  constant SMALL : boolean := width < 31;
  signal power : integer := 0;
begin
  assert unused = 1 and unused_real = 2.0 severity failure;
  from_function <= HIGHEST;

  process (all)
  begin
    if width < 31 then
      from_process <= 2 ** width - 1;
    else
      from_process <= integer'high;
    end if;
  end process;

  gen : if SMALL generate
    power <= 2 ** width;
  end generate;

  from_choice <= 1.0 / factor when factor > 0.0 else 7.0;

  process (all)
    variable sum : real;
  begin
    sum := 3.0;
    if factor > 0.0 then
      sum := 1.0 / factor;
    end if;
    if enable and factor > 0.0 then
      sum := sum + 1.0 / factor;
    end if;
    for i in 0 to 2 loop
      if i > 0 then
        sum := sum + 1.0 / real(i);
      end if;
    end loop;
    from_real <= sum;
  end process;

  process (clk)
    variable value : integer;
  begin
    if rising_edge(clk) then
      value := 5;
      if SMALL and enable then
        value := 2 ** width;
      end if;
      case width is
        when 8 => value := value + 2 ** width;
        when others => value := value - 1;
      end case;
      for i in 0 to width - 1 loop
        if i < 31 then
          if data(i) = '1' then
            value := 2 ** i;
          end if;
        end if;
      end loop;
      from_clock <= value;
    end if;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end;

architecture test of t is
  type integers is array (natural range <>) of integer;
  type reals is array (natural range <>) of real;
  signal clk : std_logic := '0';
  signal small, large : integers(0 to 2);
  signal small_real, large_real : reals(0 to 1);
  signal small_data : std_logic_vector(7 downto 0) := (others => '0');
  signal large_data : std_logic_vector(39 downto 0) := (others => '0');
begin
  small_leaf : entity work.leaf generic map (8, 0.0, 1, 2.0)
    port map (clk, false, small_data, small(0), small(1), small(2),
              small_real(0), small_real(1));
  large_leaf : entity work.leaf generic map (40, 0.5, 1, 2.0)
    port map (clk, true, large_data, large(0), large(1), large(2),
              large_real(0), large_real(1));

  process
  begin
    wait for 1 ns;
    clk <= '1';
    wait for 1 ns;
    assert small(0) = 255 and small(1) = 255 and small(2) = 261 severity failure;
    assert large(0) = integer'high and large(1) = integer'high and large(2) = 4 severity failure;
    assert small_real(0) = 7.0 and small_real(1) = 4.5 severity failure;
    assert large_real(0) = 2.0 and large_real(1) = 5.5 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end;
