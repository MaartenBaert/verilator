-- DESCRIPTION: Verilator: VHDL concurrent selected assignment as the process it stands for
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The default of a port that it drives does not hold a bus

library ieee; use ieee.std_logic_1164.all;
entity driver is
  port (sel : in natural; d : in std_logic; q : out std_logic := '1';
        v : out std_logic_vector(1 downto 0) := "11");
end entity;
architecture a of driver is
begin
  with sel select q <= d when 1, 'Z' when others;
  with sel select v <= d & 'Z' when 0, "ZZ" when 1, "Z0" when others;
end architecture;

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity inner is
  port (d : in std_logic; o : out unsigned(1 downto 0));
end entity;
architecture a of inner is
begin
  with d select o <= "ZZ" when '1', "10" when others;
end architecture;

-- The default of a port that a conversion drives

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity convert is
  port (d : in std_logic; w : out std_logic_vector(1 downto 0) := "11");
end entity;
architecture a of convert is
begin
  u : entity work.inner port map (d => d, std_logic_vector(o) => w);
end architecture;

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity t is end entity;
architecture a of t is
  signal c : unsigned(4 downto 0) := (others => '0');
  signal n : natural range 0 to 31 := 0;
  signal conv : std_logic_vector(1 downto 0);
  signal q : std_logic;
  signal v : std_logic_vector(1 downto 0);
  signal p0, p1, match, late, later, held, fixed, wide, named : std_logic;
  signal part : std_logic_vector(3 downto 0);
  constant mode : integer := 3;
  impure function pick(i : natural) return natural is
  begin
    return (i + to_integer(c(1 downto 0))) mod 3;
  end function;
begin
  n <= to_integer(c);
  u : entity work.driver port map (to_integer(c(1 downto 0)), c(2), q, v);
  u2 : entity work.convert port map (c(0), conv);
  conv <= "0" & c(1) when c(0) = '1' else "ZZ";
  q <= 'Z' when c(1 downto 0) = 1 else c(3);
  v <= "Z1" when c(1 downto 0) = 0 else c(3) & c(4) when c(1 downto 0) = 1 else "1Z";
  with c(0) select (p0, p1) <= std_logic_vector'("10") when '0', c(1) & c(2) when others;
  with c select? match <= c(4) when "--1-1", c(2) when "--1-0", '0' when others;
  with n select late <= c(0) after 2 ns, '1' after 4 ns when 1, c(0) after 1 ns when others;
  later <= c(4), c(0) after 2 ns;  -- Follows c(0) too
  with n select held <= unaffected when 4 to 7, c(3) when others;
  with mode select fixed <= c(0) when 3, c(mode + 1) when 2, '1' when others;
  with n * 1000 select wide <= '1' when 0 to 9000 | 20000 to 30000, '0' when others;
  with pick(n) select named <= c(0) when 0, c(1) when 1, c(2) when others;
  with c(0) select part(1 downto 0) <= std_logic_vector(c(2 downto 1)) when '1', "10" when others;
  with c(0) select part(3 downto 2) <= std_logic_vector(c(4 downto 3)) when '1', "01" when others;

  process
    variable w : unsigned(4 downto 0);
    variable k : natural;
    function b(x : boolean) return std_logic is
    begin
      if x then return '1'; end if;
      return '0';
    end function;
  begin
    for i in 0 to 31 loop
      w := to_unsigned(i, 5);
      c <= w;
      wait for 3 ns;
      assert late = b(w(0) = '1') severity failure;
      wait for 2 ns;
      k := i mod 4;
      if k = 1 then
        assert q = w(2) and v(1) = w(3) and v(0) = w(4) severity failure;
      else
        assert q = w(3) severity failure;
      end if;
      if k = 0 then assert v(1) = w(2) and v(0) = '1' severity failure; end if;
      if k > 1 then assert v(1) = '1' and v(0) = '0' severity failure; end if;
      if w(0) = '1' then
        assert p0 = w(1) and p1 = w(2) and part = std_logic_vector(w(4 downto 3))
          & std_logic_vector(w(2 downto 1)) severity failure;
      else
        assert p0 = '1' and p1 = '0' and part = "0110" severity failure;
      end if;
      if w(0) = '1' then
        assert conv = '0' & w(1) severity failure;
      else
        assert conv = "10" severity failure;
      end if;
      if w(2) = '1' then
        assert match = b((w(0) = '1' and w(4) = '1') or w(0) = '0') severity failure;
      else
        assert match = '0' severity failure;
      end if;
      assert later = w(0) severity failure;
      if i >= 4 and i <= 7 then
        assert held = '0' severity failure;
      else
        assert held = w(3) severity failure;
      end if;
      assert late = b(i = 1 or w(0) = '1') and fixed = w(0) severity failure;
      assert wide = b(i <= 9 or (i >= 20 and i <= 30)) severity failure;
      assert named = w((i + k) mod 3) severity failure;
    end loop;
    wait;
  end process;
end architecture;
