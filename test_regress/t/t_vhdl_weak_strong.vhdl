-- DESCRIPTION: Verilator: VHDL 'H' or 'L' beside a driver that is never 'Z'
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Any other driver overrides a concurrent 'H' or 'L', whatever kind of statement it is

library ieee; use ieee.std_logic_1164.all;
entity drv is
  port (i : in std_logic; o : out std_logic; v : out std_logic_vector(1 downto 0));
end entity;
architecture a of drv is begin o <= i; v <= i & not i; end architecture;

library ieee; use ieee.std_logic_1164.all;
entity io is port (i : in std_logic; p : inout std_logic; q : inout std_logic); end entity;
architecture a of io is begin p <= i; q <= 'H'; end architecture;

library ieee; use ieee.std_logic_1164.all;
entity pull is port (p : inout std_logic); end entity;
architecture a of pull is begin p <= 'H'; end architecture;

library ieee; use ieee.std_logic_1164.all;
entity t is end entity;
architecture a of t is
  subtype v4 is std_logic_vector(3 downto 0);
  type rec_t is record a, b : std_logic; end record;
  signal x, clk : std_logic := '0';
  signal n : natural range 0 to 2 := 0;
  signal low, by_process, clocked, by_port, waits, delayed, in_child, by_child : std_logic;
  signal selected, sel_z, sel_low, only, twice, opened, up : std_logic;
  signal text : character;
  signal part, whole, by_ports, by_gen, sel_v : v4;
  signal r : rec_t;
begin
  low <= 'L'; low <= not x;
  by_process <= 'H'; process (all) begin by_process <= x; end process;
  clocked <= 'H'; process (clk) begin if rising_edge(clk) then clocked <= x; end if; end process;
  by_port <= 'H'; by_ports <= "HHHH";
  u1 : entity work.drv port map (x, by_port, by_ports(1 downto 0));
  waits <= 'H'; process begin waits <= x; wait on x; end process;
  delayed <= 'H'; delayed <= x after 100 ps;
  u2 : entity work.io port map (x, in_child, by_child); in_child <= 'H'; by_child <= x;
  only <= 'H';
  twice <= 'H'; twice <= 'H'; twice <= x; twice <= 'Z';
  opened <= 'H'; opened <= '0' when x = '0' else 'Z';
  u3 : entity work.pull port map (up); up <= '0' when x = '0' else 'Z';
  text <= 'H';  -- A character is no level
  part <= "HLHL"; part(1) <= x; part(2) <= not x;
  whole(3 downto 2) <= "HL"; whole <= x & x & x & x;
  by_gen <= (others => 'H');
  g1 : for q in 0 to 3 generate by_gen(q) <= x when q < 2 else 'Z'; end generate;
  r.a <= 'H'; r.b <= 'L'; r.a <= x;

  -- A selected assignment is one driver, not one for each choice
  selected <= 'H'; with n select selected <= '0' when 0, '1' when 1, '0' when others;
  sel_z <= 'Z'; with n select sel_z <= '0' when 0, '1' when 1, '0' when others;
  sel_low <= 'L'; with n select sel_low <= '1' when 0, 'Z' when 1, '1' when others;
  sel_v <= "HLHL"; with n select sel_v <= "0000" when 0, "Z1Z1" when 1, "0101" when others;

  process
    variable b : std_logic;
  begin
    for m in 0 to 5 loop
      n <= m mod 3;
      clk <= '0'; wait for 1 ns;
      clk <= '1'; wait for 1 ns;
      b := x;
      assert to_x01(low) = not b severity failure;
      assert by_process = b and clocked = b and by_port = b and waits = b severity failure;
      assert delayed = b and in_child = b and by_child = b and twice = b severity failure;
      assert to_x01(only) = '1' and to_x01(opened) = b severity failure;
      assert to_x01(up) = b and text = 'H' severity failure;
      assert to_x01(part) = '1' & not b & b & '0' and whole = (3 downto 0 => b) severity failure;
      assert to_x01(by_ports) = "11" & b & not b severity failure;
      assert to_x01(by_gen) = "11" & b & b and to_x01(r.a & r.b) = b & '0' severity failure;
      case n is
        when 0 =>
          assert selected = '0' and sel_z = '0' and sel_low = '1' severity failure;
          assert sel_v = "0000" severity failure;
        when 1 =>
          assert selected = '1' and sel_z = '1' and to_x01(sel_low) = '0' severity failure;
          assert to_x01(sel_v) = "1111" severity failure;
        when 2 =>
          assert selected = '0' and sel_z = '0' and sel_low = '1' severity failure;
          assert sel_v = "0101" severity failure;
      end case;
      x <= not x;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
