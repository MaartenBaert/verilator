-- DESCRIPTION: Verilator: attributes of a subtype that an attribute gives
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity t is
end entity t;
architecture a of t is
  type nib is array (natural range <>) of std_logic_vector(5 downto 2);
  type fix is array (1 to 3) of unsigned(0 to 6);
  type two is array (0 to 1, 4 downto 2) of std_logic_vector(8 downto 1);
  type deep is array (0 to 2) of nib(3 to 4);
  type rec is record m : nib(7 downto 6); k : integer range 3 to 9; end record;
  subtype sn is nib(0 to 1);
  signal n : nib(10 to 12);
    signal r : rec;
    signal d : deep;
    signal t : two;
    signal w : std_logic_vector(9 downto 3);
  constant C1 : natural := sn'element'length;
  constant C2 : natural := fix'element'right;
  signal x : std_logic_vector(two'element'length + C1 - 1 downto 0) := (others => '1');
begin
  process
    subtype idx is natural range n'subtype'range;
    alias al is n(11);
    variable text : string(1 to 12) := (others => '-');
    variable at : natural := 0;
  begin
    assert C1 = 4 report "C1" severity failure;
    assert C2 = 6 report "C2" severity failure;
    assert x'length = 12 report "x" severity failure;
    assert fix'element'length = 7 report "fix" severity failure;
    assert two'element'left = 8 report "two" severity failure;
    assert deep'element'length = 2 report "deep" severity failure;
    assert deep'element'element'left = 5 report "deepe" severity failure;
    assert n'element'right = 2 report "n" severity failure;
    assert n'subtype'left = 10 report "nsub" severity failure;
    assert n'subtype'element'low = 2 report "nl" severity failure;
    assert r.m'element'high = 5 report "r" severity failure;
    assert r.m'subtype'right = 6 report "rs" severity failure;
    assert r.k'subtype'high = 9 report "k" severity failure;
    assert d(1)'element'left = 5 report "d" severity failure;
    assert d(1)'subtype'left = 3 report "ds" severity failure;
    assert t'element'low = 1 report "t" severity failure;
    assert idx'high = 12 report "idx" severity failure;
    assert w(8 downto 5)'subtype'left = 8 report "ws" severity failure;
    assert al'subtype'left = 5 report "al" severity failure;
    assert n'subtype'ascending severity failure;
    for i in n'element'range loop at := at + 1; text(at) := character'val(48 + i);
    end loop;
    for i in fix'element'reverse_range loop at := at + 1; text(at) := character'val(48 + i);
    end loop;
    assert text = "54326543210-" severity failure;
    report "all checks passed";
    std.env.finish;
    wait;
  end process;
end;
