-- DESCRIPTION: Verilator: VHDL component ports of each mode with a default, left open
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity leaf is
  port (
    a : in std_logic_vector(3 downto 0) := "0000";
    b : in std_logic_vector(3 downto 0) := "0000";
    x : out std_logic_vector(3 downto 0) := "0000";
    y : buffer std_logic_vector(3 downto 0) := "0000";
    z : inout std_logic_vector(3 downto 0) := "0000";
    sum : out std_logic_vector(3 downto 0)
  );
end;

architecture test of leaf is
begin
  x <= a;
  y <= not a;
  z <= a xor b;
  -- What the ports have inside, whether they are open or not
  sum <= x xor y xor z;
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end;

architecture test of t is
  -- The entity has other defaults
  component leaf is
    port (
      a : in std_logic_vector(3 downto 0) := "0110";
      b : in std_logic_vector(3 downto 0) := "0101";
      x : out std_logic_vector(3 downto 0) := "1111";
      y : buffer std_logic_vector(3 downto 0) := "1111";
      z : inout std_logic_vector(3 downto 0) := "1111";
      sum : out std_logic_vector(3 downto 0) := "1111"
    );
  end component;
  signal a, x, y, z : std_logic_vector(3 downto 0);
  signal x_part, y_part, z_part : std_logic_vector(1 downto 0);
  type sums_t is array (0 to 6) of std_logic_vector(3 downto 0);
  signal sums : sums_t;
begin
  all_there : leaf port map (a, "0011", x, y, z, sums(0));
  left_out : leaf port map (a => a, sum => sums(1));
  is_open : leaf port map (a => a, b => open, x => open, y => open, z => open, sum => sums(2));
  inputs_out : leaf port map (sum => sums(3));
  no_sum : leaf port map (a => a, b => a);
  some : leaf
    port map (
      a(3 downto 2) => a(1 downto 0), a(1 downto 0) => open,
      b => open,
      x(3 downto 2) => x_part, x(1 downto 0) => open,
      y(1 downto 0) => y_part, y(3 downto 2) => open,
      z(2 downto 1) => z_part, z(0) => open, z(3) => open,
      sum => sums(4)
    );
  halves : leaf
    port map (a => a, sum(3 downto 2) => sums(5)(3 downto 2), sum(1 downto 0) => open);

  process
  begin
    for i in 0 to 15 loop
      a <= "0000";
      for k in 0 to 3 loop
        if (i / 2 ** k) mod 2 = 1 then
          a(k) <= '1';
        end if;
      end loop;
      wait for 1 ns;
      assert x = a and y = not a and z = (a xor "0011") severity failure;
      -- The sum is the complement of z
      assert sums(0) = not (a xor "0011") severity failure;
      assert sums(1) = not (a xor "0101") severity failure;
      assert sums(2) = sums(1) severity failure;
      assert sums(3) = "1100" severity failure;
      assert x_part = a(1 downto 0) and y_part = "01" severity failure;
      assert z_part = (a(0) xor '1') & '1' severity failure;
      assert sums(4) = not ((a(1 downto 0) & "10") xor "0101") severity failure;
      assert sums(5)(3 downto 2) = sums(1)(3 downto 2) severity failure;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end;
