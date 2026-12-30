-- DESCRIPTION: Verilator: VHDL clocks through logic of every kind
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A register behind the logic samples what a register in front of it had before the edge, whatever
-- the logic drives: part of a signal that a register drives too, or a bus.  A VHDL simulator gives
-- the new value, as such a clock arrives some delta cycles late.

library ieee;
use ieee.std_logic_1164.all;

entity pad is
  port (en : in std_logic; clk : in std_logic; io : inout std_logic);
end;

architecture a of pad is
begin
  process (en, clk)
  begin
    if en = '1' then io <= clk; else io <= 'Z'; end if;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is end;

architecture a of t is
  type rec is record
    k : std_logic;
    v : std_logic_vector(1 downto 0);
  end record;
  type arr is array (0 to 1) of std_logic_vector(1 downto 0);

  constant count : natural := 11;
  signal clk, en : std_logic := '0';
  signal d : std_logic_vector(3 downto 0) := x"0";
  signal ck : std_logic_vector(count - 1 downto 0);
  type samples is array (0 to count - 1) of std_logic_vector(3 downto 0);
  signal q : samples := (others => x"0");
  signal beside, beside_async, latched : std_logic_vector(1 downto 0) := "00";
  signal r : rec := ('0', "00");
  signal m : arr := (others => "00");
  signal bus1, bus2, bus3, bus4, bus5, readback : std_logic;

  function gate(c, e : std_logic) return std_logic is
  begin
    if e = '1' then return c; end if;
    return 'Z';
  end;
begin
  -- Part of a signal
  with en select beside(0) <= clk when '1', '0' when others;
  process (all)
  begin
    if en = '1' then beside_async(1) <= clk; else beside_async(1) <= '0'; end if;
    if en = '1' then latched(0) <= clk; else latched(0) <= '0'; end if;
    r.k <= clk and en;
    m(1)(0) <= clk and en;
  end process;
  process (clk, en)
  begin
    if en = '0' then
      beside_async(0) <= '1';
    elsif rising_edge(clk) then
      beside_async(0) <= d(0);
    end if;
    if rising_edge(clk) then
      beside(1) <= d(1);
      r.v <= d(1 downto 0);
      m(0) <= d(1 downto 0);
      m(1)(1) <= d(2);
    end if;
  end process;
  process (all)
  begin
    if d(0) = '1' then latched(1) <= d(1); end if;
  end process;

  -- A bus with one driver, two or a pull, and through a port
  with en select bus1 <= clk when '1', 'Z' when others;
  process (all)
  begin
    if en = '1' then bus2 <= clk; else bus2 <= 'Z'; end if;
    readback <= bus2;
  end process;
  bus3 <= gate(clk, en);
  with en select bus4 <= clk when '1', 'Z' when others;
  with en select bus4 <= '0' when '0', 'Z' when others;
  bus4 <= 'L';
  u_pad : entity work.pad port map (en, clk, bus5);

  ck <= readback & bus5 & bus4 & bus3 & bus2 & bus1 & m(1)(0) & r.k & latched(0) & beside_async(1)
        & beside(0);

  process (clk)
  begin
    if rising_edge(clk) then d <= d(2 downto 0) & not d(3); end if;
  end process;

  behind : for i in q'range generate
    process (ck(i))
    begin
      if rising_edge(ck(i)) then q(i) <= d; end if;
    end process;
  end generate;

  process
    variable before : std_logic_vector(3 downto 0);
  begin
    en <= '1';
    wait for 1 ns;
    for step in 1 to 10 loop
      before := d;
      clk <= '1';
      wait for 1 ns;
      assert d /= before severity failure;
      for i in q'range loop
        assert q(i) = before report "register " & integer'image(i) severity failure;
      end loop;
      clk <= '0';
      wait for 1 ns;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end;
