-- DESCRIPTION: Verilator: VHDL case alternatives that a constant selector rules out
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The slices of an alternative that cannot run may be out of range

library ieee; use ieee.std_logic_1164.all;
entity s is generic (n : integer := 2; w : natural := 8);
port (a : in std_logic_vector(w - 1 downto 0); state : in natural;
q : out std_logic_vector(31 downto 0)); end entity;
architecture a of s is
  function f(m : integer; x : std_logic_vector) return std_logic_vector is
    variable r : std_logic_vector(15 downto 0) := (others => '0');
  begin
    case m is
      when 1 => r(7 downto 0) := x;
      when 2 => r(15 downto 8) := x;
      when others => r(8 * m - 1 downto 8 * m - 8) := x;
    end case;
    return r;
  end;
begin
  process (all)
    variable t : std_logic_vector(31 downto 0);
  begin
    t := (others => '0');
    case w is
      when 8 =>
        case state is
          when 0 => t(1 * w - 1 downto 0) := a;
          when 1 => t(2 * w - 1 downto w) := a;
          when 2 => t(3 * w - 1 downto 2 * w) := a;
          when 3 => t(4 * w - 1 downto 3 * w) := a;
          when others => null;
        end case;
      when 16 =>
        case state is
          when 0 => t(1 * w - 1 downto 0) := a;
          when 1 => t(2 * w - 1 downto w) := a;
          when others => null;
        end case;
      when 100 to 1000000 => t(w - 1 downto 99) := (others => '1');
      when others => t(3 downto 0) := f(n, a(7 downto 0))(3 + 8 downto 8);
    end case;
    case n is
      when 1 => t(31 downto 30) := "11";
      when 3 | 4 => t(8 * (n + 2) - 1 downto 32) := x"ee";
      when others => t(31) := '1';
    end case;
    q <= t;
  end process;
end architecture;
library ieee; use ieee.std_logic_1164.all;
entity t is end entity;
architecture a of t is
  signal st : natural := 0;
  signal q8, q16, q9 : std_logic_vector(31 downto 0);
begin
  u8 : entity work.s port map (x"5a", st, q8);
  u16 : entity work.s generic map (1, 16) port map (x"1234", st, q16);
  u9 : entity work.s generic map (2, 9) port map ("0" & x"a7", st, q9);
  process begin
    st <= 2; wait for 1 ns;
    assert q8 = x"805a0000" and q16 = x"c0000000" and q9 = x"80000007" severity failure;
    st <= 1; wait for 1 ns;
    assert q8 = x"80005a00" and q16 = x"d2340000" and q9 = x"80000007" severity failure;
    wait;
  end process;
end architecture;
