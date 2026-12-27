-- DESCRIPTION: Verilator: VHDL forms of the same register or latch
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity ff is
  port (clk, d : in std_logic; q : out std_logic := '0');
end;

architecture rtl of ff is
begin
  process (clk) begin
    if rising_edge(clk) then
      q <= d;
    end if;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;

entity forms is
  port (
    clk, rst, en, a, b : in std_logic;
    ffs, resets, latches : out std_logic_vector(0 to 11) := (others => '0'));
end;

architecture rtl of forms is
  type pair_t is record
    ck, d : std_logic;
  end record;
  type pairs_t is array (0 to 1) of pair_t;
  signal pairs : pairs_t;
  signal clks : std_logic_vector(1 downto 0);
  alias clk_alias : std_logic is clks(1);
  signal data : std_logic;

  procedure reg(signal k, d : in std_logic; signal q : out std_logic) is
  begin
    if rising_edge(k) then
      q <= d;
    end if;
  end procedure;
  procedure reg_reset(signal k, r, d : in std_logic; signal q : out std_logic) is
  begin
    if r = '1' then
      q <= '1';
    elsif rising_edge(k) then
      q <= d;
    end if;
  end procedure;
  procedure latch(signal e, d : in std_logic; signal q : out std_logic) is
  begin
    if e = '1' then
      q <= d;
    end if;
  end procedure;
  function up(signal s : std_logic) return boolean is
  begin
    return s'event and s = '1';
  end function;
begin
  clks <= clk & clk;
  data <= a xor b;
  pairs(0) <= (not clk, a);
  pairs(1) <= (clk, a xor b);

  -- Registers of data on the rising edge of clk
  process (clk) begin
    if rising_edge(clk) then
      ffs(0) <= data;
    end if;
  end process;
  ffs(1) <= data when rising_edge(clk);
  process (pairs) begin
    if rising_edge(pairs(1).ck) then
      ffs(2) <= pairs(1).d;
    end if;
  end process;
  process (clk_alias) begin
    if clk_alias'event and clk_alias = '1' then
      ffs(3) <= data;
    end if;
  end process;
  gen : for i in 0 to 1 generate
    process (clks(i)) begin
      if rising_edge(clks(i)) then
        ffs(4 + i) <= data;
      end if;
    end process;
  end generate;
  reg(clks(0), data, ffs(6));
  u : entity work.ff port map (not pairs(0).ck, a xor b, ffs(7));
  process begin
    wait until clks(0) = '1';
    ffs(8) <= data;
  end process;
  process (clk)
    variable v : std_logic := '0';
  begin
    if clk'event then
      case clk is
        when '1' => v := data;
        when others => null;
      end case;
    end if;
    ffs(9) <= v;
  end process;
  process (clk) begin
    if up(clk) then
      ffs(10) <= data;
    end if;
  end process;
  ffs(11) <= unaffected when not rising_edge(clk) else data;

  -- Those that rst sets
  process (clk, rst) begin
    if rst = '1' then
      resets(0) <= '1';
    elsif rising_edge(clk) then
      resets(0) <= data;
    end if;
  end process;
  resets(1) <= '1' when rst = '1' else data when rising_edge(clk);
  process (clk, rst) begin
    if rising_edge(clk) then
      resets(2) <= data;
      resets(3) <= data;
    end if;
    if rst = '1' then
      resets(2) <= '1';
      resets(3) <= '1';
    end if;
  end process;
  reg_reset(clks(1), rst, data, resets(4));
  process (all) begin
    case rst is
      when '1' => resets(5) <= '1';
      when others =>
        if rising_edge(clk) then
          resets(5) <= data;
        end if;
    end case;
  end process;
  process begin
    if rst = '1' then
      resets(6) <= '1';
    elsif rising_edge(clk) then
      resets(6) <= data;
    end if;
    wait on clk, rst;
  end process;
  process (clk, rst)
    variable v : std_logic := '0';
  begin
    if rst = '1' then
      v := '1';
    elsif rising_edge(clk) then
      v := data;
    end if;
    resets(7) <= v;
  end process;
  process (clk, rst) begin  -- Registers with a different reset in one process
    if rst = '1' then
      resets(8) <= '1';
    elsif rising_edge(clk) then
      resets(8) <= data;
      resets(9) <= data;
    end if;
    if rst = '1' then
      resets(9) <= '1';
    end if;
  end process;
  process (clks, rst) begin
    if rst = '1' then
      resets(10) <= '1';
    elsif clks'event and clks = "11" then
      resets(10) <= data;
    end if;
  end process;
  process (clk) begin  -- The list lacks rst, which synthesis ignores
    if rst = '1' then
      resets(11) <= '1';
    elsif rising_edge(clk) then
      resets(11) <= data;
    end if;
  end process;

  -- Latches of data that are open while en is '1'
  process (en, data) begin
    if en = '1' then
      latches(0) <= data;
    end if;
  end process;
  latches(1) <= data when en = '1';
  latches(2) <= data when en = '1' else unaffected;
  with en select latches(3) <= data when '1', unaffected when others;
  latch(en, data, latches(4));
  process (all) begin
    case en is
      when '1' => latches(5) <= data;
      when others => null;
    end case;
  end process;
  process begin
    if en = '1' then
      latches(6) <= data;
    end if;
    wait on en, data;
  end process;
  process (all)
    variable v : std_logic := '0';
  begin
    if en = '1' then
      v := data;
    end if;
    latches(7) <= v;
  end process;
  process (all) begin
    if en = '1' then
      latches(8) <= a;
      if b = '1' then
        latches(8) <= not a;
      end if;
    end if;
  end process;
  latches(9) <= data when en = '1' else latches(9);
  latches(10) <= unaffected when en = '0' else data;
  process (en, a) begin  -- The list lacks b
    if en = '1' then
      latches(11) <= a xor b;
    end if;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;

entity t is
end;

architecture sim of t is
  signal clk, rst, en, a, b : std_logic := '0';
  signal ffs, resets, latches : std_logic_vector(0 to 11);
begin
  u : entity work.forms port map (clk, rst, en, a, b, ffs, resets, latches);

  process
    variable lfsr : std_logic_vector(15 downto 0) := x"ace1";
    variable ff, reset, latch : std_logic := '0';
    variable old : std_logic;
    variable changes : integer := 0;
  begin
    wait for 1 ns;
    for i in 1 to 2000 loop
      old := clk;
      -- One input changes at a time
      case lfsr(2 downto 0) is
        when "000" => rst <= not rst;
        when "001" => en <= not en;
        when "010" | "011" => a <= not a;
        when "100" => b <= not b;
        when others => clk <= not clk;
      end case;
      wait for 1 ns;
      if old = '0' and clk = '1' then
        if ff /= (a xor b) then
          changes := changes + 1;
        end if;
        ff := a xor b;
        reset := a xor b;
      end if;
      if rst = '1' then
        reset := '1';
      end if;
      if en = '1' then
        latch := a xor b;
      end if;
      assert ffs = (0 to 11 => ff) report "register " & to_string(ffs) severity failure;
      assert resets = (0 to 11 => reset) report "reset " & to_string(resets) severity failure;
      assert latches = (0 to 11 => latch) report "latch " & to_string(latches) severity failure;
      lfsr := lfsr(14 downto 0)
              & (lfsr(15) xor lfsr(13) xor lfsr(12) xor lfsr(10));
    end loop;
    assert changes > 100 severity failure;
    std.env.finish;
    wait;
  end process;
end;
