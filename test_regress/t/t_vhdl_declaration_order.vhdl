-- DESCRIPTION: Verilator: declarations that need the ones before them, in every declarative part
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
package p is
  type cset is array (0 to 3) of boolean;
  function sub(a, b : cset) return boolean;
  alias "<=" is sub [cset, cset return boolean];
  function plus3(a, b : cset) return cset;
  alias "+" is plus3 [cset, cset return cset];
  function log(n : natural) return natural;
  constant W : natural := log(12);                      -- complete only with the body
  subtype word is unsigned(W - 1 downto 0);
  constant TOP : natural := word'high;
  type words is array (0 to TOP) of word;
  constant INIT : words := (others => to_unsigned(TOP, W));
end;
package body p is
  function sub(a, b : cset) return boolean is begin for i in a'range loop if a(i) and not b(i) then return false; end if; end loop; return true; end;
  function plus3(a, b : cset) return cset is begin return a or not b; end;
  function log(n : natural) return natural is variable r : natural := 0; begin while 2 ** r < n loop r := r + 1; end loop; return r; end;
end;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.p.all;
entity e is
  generic (N : natural := 5);
  port (clk : in std_logic; a : in std_logic_vector(N - 1 downto 0); b : in std_logic_vector(2 downto 0); y : out std_logic_vector(31 downto 0); z : out std_logic_vector(15 downto 0));
  subtype ar is natural range a'length - 1 downto 0;
  constant AH : natural := ar'high + 1;
  type two is array (0 to 1) of std_logic_vector(AH downto 0);
  signal es : two := (others => (others => '1'));
end;
architecture x of e is
  subtype br is natural range b'length + ar'high downto AH;
  constant BH : natural := br'high;
  signal v : std_logic_vector(BH downto 0);
  type vs is array (0 to 1) of std_logic_vector(v'range);
  function both(q : std_logic_vector) return vs is begin return (q, not q); end;
  signal pair : vs;
begin
  v(ar) <= a; v(br) <= b;
  pair <= both(v);
  bl : block is
    subtype r0 is natural range a'length - 1 downto 0;
    subtype r1 is natural range b'length + r0'high downto r0'high + 1;
    constant K : natural := r1'high + 1;
    subtype r2 is natural range es(0)'length + K downto K + 1;
    signal w, w1 : std_logic_vector(r2'high downto 0) := (others => '0');
    type mem is array (0 to 3) of std_logic_vector(w'range);
    impure function init return mem is variable m : mem := (others => (others => '0')); begin for i in m'range loop m(i)(K) := '1'; m(i)(i) := '1'; end loop; return m; end;
    signal ram : mem := init;
    constant KL : natural := ram'length;
    alias low is w(r0);
  begin
    w(r0) <= a; w(r1) <= b; w(K) <= '1'; w(r2) <= es(1);
    process (clk)
      subtype idx is natural range 0 to KL - 1;
      constant LAST : idx := idx'high;
      type st is array (idx) of std_logic_vector(low'range);
      variable s : st := (others => (others => '1'));
      alias old : std_logic_vector(low'length downto 1) is s(LAST);
      constant OL : natural := old'high;
    begin
      if rising_edge(clk) then
        z(OL - 1 downto 0) <= old; z(15 downto OL) <= (others => '0'); s(1 to LAST) := s(0 to LAST - 1); s(0) := low;
        ram(to_integer(unsigned(a(1 downto 0)))) <= w; w1 <= ram(to_integer(unsigned(b(1 downto 0))));
      end if;
    end process;
    y(w'range) <= w1 xor w; y(15 downto w'length) <= (others => '0');
  end block;
  g : for i in 0 to 1 generate
    subtype r is natural range pair(i)'high downto i;
    signal part : std_logic_vector(r);
    constant PL : natural := part'length;
  begin
    part <= pair(i)(r);
    y(24 + i) <= part(part'low) xor part(PL - 1 + i);
  end generate;
  y(26) <= '1' when cset'(a(0) = '1', false, a(1) = '1', true) <= cset'(true, false, b(0) = '1', b(1) = '1') else '0';
  y(30 downto 27) <= "1010" when W = 4 and INIT(3) = 3 and cset'(a(0) = '1', false, a(1) = '1', b(2) = '1') + cset'(b(1) = '1', false, true, false) = cset'(true, true, false, true) else "0001";
  y(23 downto 16) <= std_logic_vector(resize(INIT(2), 8));
  y(31) <= '0';
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity t;

architecture sim of t is
  signal clk : std_logic := '0';
  signal a : std_logic_vector(4 downto 0) := "00000";
  signal b : std_logic_vector(2 downto 0) := "000";
  signal y : std_logic_vector(31 downto 0);
  signal z : std_logic_vector(15 downto 0);
  type table is array (0 to 40) of std_logic_vector(47 downto 0);
  constant expected : table := (
    x"50037E01001F",
    x"0F037E6F001F",
    x"09037ECA001F",
    x"51037E37001F",
    x"5303009C0000",
    x"0C0300840007",
    x"0A030084000E",
    x"520300840015",
    x"50030084001C",
    x"0F03009C0003",
    x"0903008C000A",
    x"5103009C0011",
    x"5303008C0018",
    x"0C030084001F",
    x"0A0300840006",
    x"52030084000D",
    x"500300840014",
    x"0F03008C001B",
    x"0903009C0002",
    x"5103008C0009",
    x"5303009C0010",
    x"0C0300840017",
    x"0A030084001E",
    x"520300840005",
    x"50030084000C",
    x"0F03009C0013",
    x"0903008C001A",
    x"5103009C0001",
    x"5303008C0008",
    x"0C030084000F",
    x"0A0300840016",
    x"52030084001D",
    x"500300840004",
    x"0F03008C000B",
    x"0903009C0012",
    x"5103008C0019",
    x"5303009C0000",
    x"0C0300840007",
    x"0A030084000E",
    x"520300840015",
    x"50030084001C"
  );
begin
  u : entity work.e port map (clk, a, b, y, z);
  check : process
  begin
    for i in expected'range loop
      a <= std_logic_vector(to_unsigned(i * 7 mod 32, 5));
      b <= std_logic_vector(to_unsigned(i * 3 mod 8, 3));
      wait for 1 ns;
      clk <= '1';
      wait for 1 ns;
      assert y & z = expected(i) report "step " & integer'image(i) severity failure;
      clk <= '0';
    end loop;
    report "all checks passed";
    std.env.finish;
    wait;
  end process check;
end architecture sim;
