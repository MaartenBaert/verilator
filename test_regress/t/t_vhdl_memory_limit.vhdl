-- DESCRIPTION: Verilator: memory of as many bits as an object may have
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity ram is
  generic (aw : positive);
  port (
    clk : in std_logic;
    we : in std_logic;
    wa, ra : in unsigned(aw - 1 downto 0);
    d : in std_logic_vector(31 downto 0);
    q : out std_logic_vector(31 downto 0));
end entity;

architecture rtl of ram is
  type mem_t is array (0 to 2**aw - 1) of std_logic_vector(31 downto 0);
  signal mem : mem_t := (others => x"0badcafe");
begin
  process (clk)
  begin
    if rising_edge(clk) then
      if we = '1' then
        mem(to_integer(wa)) <= d;
      end if;
      q <= mem(to_integer(ra));
    end if;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is end entity;

architecture a of t is
  constant AW : positive := 23;  -- 2**28 bits
  signal clk : std_logic := '0';
  signal we : std_logic := '0';
  signal wa, ra : unsigned(AW - 1 downto 0) := (others => '0');
  signal d, q : std_logic_vector(31 downto 0) := (others => '0');
begin
  dut : entity work.ram generic map (AW) port map (clk, we, wa, ra, d, q);

  process
    type list_t is array (natural range <>) of natural;
    -- The first and the last words, and those where an address in bits or bytes gets another bit
    constant WORDS : list_t
      := (0, 1, 2**11 - 1, 2**11, 2**16, 2**21 - 1, 2**21, 2**22 - 1, 2**22, 2**23 - 2, 2**23 - 1);
    procedure cycle is
    begin
      clk <= '0';
      wait for 1 ns;
      clk <= '1';
      wait for 1 ns;
    end procedure;
  begin
    for i in WORDS'range loop
      ra <= to_unsigned(WORDS(i), AW);
      cycle;
      assert q = x"0badcafe" severity failure;
    end loop;
    we <= '1';
    for i in WORDS'range loop
      wa <= to_unsigned(WORDS(i), AW);
      d <= std_logic_vector(to_unsigned(WORDS(i) + 5, 32));
      cycle;
    end loop;
    we <= '0';
    for i in WORDS'range loop
      ra <= to_unsigned(WORDS(i), AW);
      cycle;
      assert q = std_logic_vector(to_unsigned(WORDS(i) + 5, 32)) severity failure;
    end loop;
    ra <= to_unsigned(2**23 - 3, AW);
    cycle;
    assert q = x"0badcafe" severity failure;
    ra <= to_unsigned(2, AW);
    cycle;
    assert q = x"0badcafe" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
