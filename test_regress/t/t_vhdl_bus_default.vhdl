-- DESCRIPTION: Verilator: VHDL defaults of signals that several may drive
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The default is the initial value of each driver, not one more driver, so logic replaces it at
-- once. A pull shows what is released.

library ieee;
use ieee.std_logic_1164.all;

entity pads is
  port (en : in std_logic;
        d : in std_logic;
        o : out std_logic := '1';
        io : inout std_logic := '1';
        undriven : inout std_logic_vector(1 downto 0) := "10";
        partly : out std_logic_vector(2 downto 0) := "101");
end;

architecture a of pads is
begin
  o <= d when en = '1' else 'Z';
  io <= d when en = '1' else 'Z';
  partly(1) <= d;
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is end;

architecture a of t is
  type pair is record
    x : std_logic;
    y : std_logic_vector(1 downto 0);
  end record;

  signal clk, en, en2, d : std_logic := '0';
  signal conc, comb, vari : std_logic := '1';
  signal parts : std_logic_vector(1 downto 0) := "11";
  signal rec : pair := ('1', "11");
  signal o, io : std_logic := '1';
  signal kept : std_logic;
  signal low, always_on : std_logic := '0';
  signal reg : std_logic := 'Z';
  signal undriven : std_logic_vector(1 downto 0);
  signal partly : std_logic_vector(2 downto 0);
  -- These sample a bus and are none
  type words is array (0 to 1) of std_logic_vector(1 downto 0);
  signal sampled : std_logic := '1';
  signal chain : std_logic_vector(1 downto 0) := "11";
  signal ram : words := ("11", "10");
  signal state, next_state : pair := ('1', "11");
  signal beside : std_logic_vector(1 downto 0) := "00";
  signal readers : std_logic_vector(9 downto 0);
begin
  conc <= d when en = '1' else 'Z';
  conc <= 'L';

  process (all)
  begin
    if en = '1' then comb <= d; else comb <= 'Z'; end if;
  end process;
  comb <= 'L';

  process (all)
    variable v : std_logic;
  begin
    if en = '1' then v := d; else v := 'Z'; end if;
    vari <= v;
  end process;
  vari <= 'L';

  -- The default of a variable is its value
  process
    variable v : std_logic_vector(0 to 1) := "1Z";
  begin
    kept <= v(0);
    wait until rising_edge(clk);
    v(0) := 'Z';
  end process;
  kept <= 'L';

  bits : for i in parts'range generate
    parts(i) <= d when en = '1' else 'Z';
    parts(i) <= 'L';
  end generate;

  rec.x <= d when en = '1' else 'Z';
  rec.y <= d & d when en = '1' else "ZZ";
  rec.x <= 'L';
  rec.y <= "LL";

  u_pads : entity work.pads port map (en, d, o, io, undriven, partly);
  o <= 'L';
  io <= 'L';

  low <= d when en = '1' else 'Z';
  low <= 'H';

  -- One driver that never releases the signal, and one that does
  always_on <= not d;
  always_on <= not d when en = '1' else 'Z';

  -- A register may start released
  process (clk)
  begin
    if rising_edge(clk) then
      if en = '1' then reg <= d; else reg <= 'Z'; end if;
    end if;
  end process;
  reg <= '1' when en2 = '1' else 'Z';
  reg <= 'L';

  next_state <= (conc, state.y(0) & state.x);
  process (clk)
  begin
    if rising_edge(clk) then
      sampled <= conc;
      chain <= chain(0) & io;
      ram(1) <= o & not o;
      state <= next_state;
      beside(1) <= d;
    end if;
  end process;
  beside(0) <= d when en = '1' else 'Z';
  beside(0) <= 'L';
  readers <= to_x01(sampled & chain & ram(0) & ram(1) & state.x & state.y(1) & beside(1));

  process
    procedure check(buses : std_logic; pulled_up : std_logic; r : std_logic; k : std_logic) is
      variable got : std_logic_vector(9 downto 0);
    begin
      wait for 1 ns;
      got := to_x01(conc & comb & vari & parts & rec.x & rec.y & o & io);
      assert got = (9 downto 0 => buses) report "buses " & to_string(got) severity failure;
      assert to_x01(low) = pulled_up report "low" severity failure;
      assert to_x01(always_on) = not d report "always_on" severity failure;
      assert to_x01(reg) = r report "reg" severity failure;
      assert to_x01(kept) = k report "kept" severity failure;
      assert undriven = "10" report "undriven" severity failure;
      assert partly = '1' & d & '1' report "partly" severity failure;
    end;
  begin
    check('0', '1', '0', '1');
    assert readers = "1111110110" report to_string(readers) severity failure;
    en2 <= '1';
    check('0', '1', '1', '1');
    en2 <= '0';
    d <= '1';
    en <= '1';
    check('1', '1', '0', '1');
    clk <= '1';
    check('1', '1', '1', '0');
    clk <= '0';
    d <= '0';
    check('0', '0', '1', '0');
    clk <= '1';
    check('0', '0', '0', '0');
    clk <= '0';
    en <= '0';
    check('0', '1', '0', '0');
    clk <= '1';
    check('0', '1', '0', '0');
    assert readers = "0001101010" report to_string(readers) severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end;
