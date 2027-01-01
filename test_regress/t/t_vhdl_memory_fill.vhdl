-- DESCRIPTION: Verilator: initial values that repeat an element of any width
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity fill is
  generic (w, n : positive);
  port (clk : in std_logic; wrong : out natural);
end entity;

architecture rtl of fill is
  type mem_t is array (0 to n - 1) of std_logic_vector(w - 1 downto 0);
  function pattern return std_logic_vector is
    variable r : std_logic_vector(w - 1 downto 0);
    variable seed : unsigned(15 downto 0) := to_unsigned(w * 77 + 1, 16);
  begin
    for i in r'range loop
      r(i) := seed(0) xor seed(2) xor seed(3) xor seed(5);
      seed := r(i) & seed(15 downto 1);
    end loop;
    r(0) := '1';
    return r;
  end function;
  constant WORD : std_logic_vector(w - 1 downto 0) := pattern;
  signal mem : mem_t := (others => WORD);
  signal almost : mem_t := (n - 1 => not WORD, others => WORD);
  signal start : mem_t := (0 => WORD, others => (others => '0'));
  signal i : natural := 0;
begin
  -- Each is written, or it would be a constant where it is read
  process (clk)
  begin
    if rising_edge(clk) then
      if i < n then
        if mem(i) /= WORD then
          wrong <= wrong + 1;
        end if;
        if (i < n - 1 and almost(i) /= WORD) or (i = n - 1 and almost(i) /= not WORD) then
          wrong <= wrong + 1;
        end if;
        if (i = 0 and start(i) /= WORD) or (i > 0 and unsigned(start(i)) /= 0) then
          wrong <= wrong + 1;
        end if;
        mem(i) <= (others => '0');
        almost(i) <= (others => '0');
        start(i) <= (others => '1');
        i <= i + 1;
      end if;
    end if;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity t is end entity;

architecture a of t is
  type list_t is array (natural range <>) of positive;
  -- 1025 bits are more than what is looked for
  constant WIDTHS : list_t := (1, 3, 7, 8, 31, 32, 33, 48, 63, 64, 65, 100, 128, 200, 1024, 1025);
  constant COUNTS : list_t := (2113, 400);
  type wrong_t is array (WIDTHS'range, COUNTS'range) of natural;
  signal wrong : wrong_t;
  signal clk : std_logic := '0';
begin
  w : for i in WIDTHS'range generate
    c : for j in COUNTS'range generate
      u : entity work.fill generic map (WIDTHS(i), COUNTS(j)) port map (clk, wrong(i, j));
    end generate;
  end generate;
  process
    variable n : natural := 0;
  begin
    while n < 2200 loop
      wait for 1 ns;
      clk <= '1';
      wait for 1 ns;
      clk <= '0';
      n := n + 1;
    end loop;
    wait for 1 ns;
    for i in WIDTHS'range loop
      for j in COUNTS'range loop
        assert wrong(i, j) = 0 report "wrong value" severity failure;
      end loop;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
