-- DESCRIPTION: Verilator: processes that drive a bus with 'Z', also from variables
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

entity drv is
  port (
    en : in std_logic;
    d : in std_logic;
    q : inout std_logic
  );
end entity;

architecture rtl of drv is
begin
  process (en, d)
    variable v : std_logic;
  begin
    v := 'Z';
    if en = '1' then
      v := d;
    end if;
    q <= v;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture rtl of t is
  subtype nibble is std_logic_vector(3 downto 0);
  signal en : std_logic := '1';
  signal nen : std_logic;
  signal d : std_logic := '1';
  signal i : integer range 0 to 3 := 3;
  signal clk : std_logic := '0';
  -- Released when en is '0', unless noted. Pulls then show which bits are.
  signal direct, by_var, by_function, by_procedure, by_wait, delayed : std_logic;
  signal clocked, always_z : std_logic;
  signal bits, joined, by_local : nibble;
  -- Shared by two processes, and by two entities
  signal two, two_direct, net : std_logic;
  signal is_low : boolean;
  signal converted, no_z : std_logic_vector(5 downto 0);

  function gate(e, x : std_logic) return std_logic is
    variable r : std_logic := 'Z';
  begin
    if e = '1' then
      r := x;
    end if;
    return r;
  end function;

  function spread(e, x : std_logic) return nibble is
    variable r : nibble;
  begin
    r := (others => 'Z');
    for k in 1 to 2 loop
      if e = '1' then
        r(k) := x;
      end if;
    end loop;
    return r;
  end function;

  procedure gate(e, x : std_logic; r : out std_logic) is
  begin
    r := gate(e, x);
  end procedure;
begin
  nen <= not en;
  direct <= 'H';
  by_var <= 'H';
  by_function <= 'H';
  by_procedure <= 'H';
  by_wait <= 'H';
  delayed <= 'H';
  clocked <= 'H';
  always_z <= 'H';
  bits <= "HHHH";
  joined <= "HHHH";
  by_local <= "HHHH";
  converted <= "HHHHHH";
  no_z <= "HHHHHH";
  no_z <= (others => 'Z');

  process (en, d)
    variable v, w : std_logic;
    variable x : nibble;
  begin
    -- The time-zero run is not a driver of its own
    if en = '1' then
      direct <= d;
    else
      direct <= 'Z';
    end if;
    v := 'Z';
    if en = '1' then
      v := d;
    end if;
    by_var <= v;
    by_function <= gate(en, d);
    by_local <= spread(en, d);
    gate(en, d, w);
    by_procedure <= w;
    -- Through other variables
    x := (others => w);
    joined <= x(1 downto 0) & '0' & d;
    is_low <= v = '0';
  end process;

  -- Each bit has its own enable
  process (en, d, i)
    variable v : nibble;
  begin
    v := (others => 'Z');
    if en = '1' then
      v(i) := d;
    end if;
    bits <= v;
  end process;

  process (en, d)
    variable v : std_logic := 'Z';
  begin
    always_z <= v;
    if en = '1' then
      two <= d;
      two_direct <= d;
    else
      two <= v;
      two_direct <= 'Z';
    end if;
  end process;

  process (nen)
    variable v : std_logic;
  begin
    v := 'Z';
    if nen = '1' then
      v := '1';
    end if;
    two <= v;
  end process;
  two_direct <= '1' when nen = '1' else 'Z';

  -- Conversions, resize and shifts move the 'Z', and to_x01 takes it away
  process (en, d)
    variable v : signed(3 downto 0);
  begin
    v := (others => 'Z');
    if en = '1' then
      v(0) := d;
    end if;
    converted <= std_logic_vector(shift_left(resize(unsigned(v), 6), 1));
    no_z <= to_x01(std_logic_vector(resize(v, 6)));
  end process;

  u_a : entity work.drv port map (en => en, d => d, q => net);
  u_b : entity work.drv port map (en => nen, d => '1', q => net);

  process
    variable v : std_logic;
  begin
    v := gate(en, d);
    by_wait <= v;
    wait on en, d;
  end process;

  process (en, d)
    variable v : std_logic;
  begin
    v := d when en = '1' else 'Z';
    delayed <= v after 0 ns;
  end process;

  process (clk)
    variable v : std_logic;
  begin
    if rising_edge(clk) then
      v := gate(en, d);
      clocked <= v;
    end if;
  end process;

  process
    -- What the signals that en releases are, with '1' for a released one
    procedure check(x : std_logic) is
      variable e : nibble;
    begin
      clk <= '0';
      wait for 1 ns;
      clk <= '1';
      wait for 1 ns;
      if en = '0' then
        assert to_x01(bits) = "1111" and to_x01(converted) = "011110" severity failure;
        assert to_x01(joined) = "110" & d severity failure;
        -- The other driver has the bus
        assert two = '1' and two_direct = '1' and net = '1' severity failure;
      else
        e := "1111";
        e(i) := x;
        assert to_x01(bits) = e and to_x01(converted) = "0111" & x & '0' severity failure;
        assert to_x01(joined) = x & x & '0' & x and is_low = (x = '0') severity failure;
        assert two = x and two_direct = x and net = x severity failure;
      end if;
      assert to_x01(direct) = x and to_x01(by_var) = x and to_x01(by_function) = x
        severity failure;
      assert to_x01(by_procedure) = x and to_x01(by_wait) = x and to_x01(delayed) = x
        severity failure;
      assert to_x01(clocked) = x and to_x01(by_local) = '1' & x & x & '1' severity failure;
      assert to_x01(always_z) = '1' and no_z(4 downto 1) /= "1111" severity failure;
    end procedure;
  begin
    wait for 1 ns;
    check('1');
    en <= '0';
    check('1');
    d <= '0';
    check('1');
    en <= '1';
    check('0');
    i <= 2;
    check('0');
    d <= '1';
    check('1');
    en <= '0';
    check('1');
    report "done";
    std.env.finish;
  end process;
end architecture;
