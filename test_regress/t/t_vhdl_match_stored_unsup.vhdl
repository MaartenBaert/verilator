-- DESCRIPTION: Verilator: VHDL matching operators with a '-' in a signal or variable
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity sub is
  port (i : in std_logic; o : out std_logic_vector(1 downto 0));
end entity;

architecture a of sub is
begin
  o <= "-1" when i = '1' else "00";
end architecture;

library ieee;
use ieee.std_logic_1164.all;

package parts is
  type part_t is record
    m, k : std_logic_vector(1 downto 0);
  end record;
end package;

library ieee;
use ieee.std_logic_1164.all;
use work.parts.all;

entity inner is  -- Its ports are associated in parts
  port (i : in part_t; o : out std_logic; n : out part_t);
end entity;

architecture a of inner is
begin
  o <= i.m ?= i.k;
  n <= (m => "-1", k => "00");
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity def is
  generic (p : std_logic_vector(1 downto 0) := "00");
  port (i : in std_logic_vector(1 downto 0); o : out std_logic);
end entity;

architecture a of def is
begin
  process (all)
    variable v : std_logic_vector(1 downto 0);
  begin
    v := p;
    o <= v ?= i;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (i : in std_logic_vector(1 downto 0); n : in integer range 0 to 1;
        o : out std_logic_vector(17 downto 0); d : out std_logic);
end entity;

architecture a of t is
  type pats_t is array (0 to 1) of std_logic_vector(1 downto 0);
  constant pats : pats_t := ("1-", "-1");
  type rec_t is record
    f, g : std_logic_vector(1 downto 0);
  end record;
  constant unknown : std_logic_vector(1 downto 0) := "X1";
  signal s : std_logic_vector(1 downto 0);
  signal r : rec_t;
  signal m, k : std_logic_vector(1 downto 0);
  component def is
    generic (p : std_logic_vector(1 downto 0) := "1-");
    port (i : in std_logic_vector(1 downto 0); o : out std_logic);
  end component;

  function choose(k : integer) return std_logic_vector is
  begin
    if k = 0 then
      return "1-";
    end if;
    return "10";
  end function;

  function both(k : std_logic) return rec_t is
    variable z : rec_t;
  begin
    z.f := "1-";
    z.g := "0" & k;
    return z;
  end function;

  function has(p, w : std_logic_vector(1 downto 0); n : integer) return std_logic is
  begin
    case p(n) is
      when '-' => return '1';
      when others => return w(n);
    end case;
  end function;

  function "??"(p : std_logic_vector) return boolean is  -- Only a condition calls it
  begin
    return std_match(p(3 downto 2), p(1 downto 0));
  end function;
begin
  o(15) <= '1' when std_logic_vector'(i & s) else '0';
  u_inner : entity work.inner port map (i.m => s, i.k => i, o => o(16), n.m => m, n.k => k);
  o(17) <= i ?= m;
  u_def : def port map (i, d);
  u : entity work.sub port map (i(0), s);
  r <= (f => "1-", g => i) when n = 0 else (others => i);
  process (all)
    variable v, w, x : std_logic_vector(1 downto 0);
  begin
    o(14 downto 0) <= (others => '0');
    v := pats(n);
    o(0) <= i ?= v;
    o(1) <= i ?= s;
    o(2) <= i ?= r.f;
    o(3) <= i ?/= choose(n);
    o(4) <= i ?= unknown;
    o(5) <= '1' when std_match(i, "-U") else '0';
    o(6) <= unsigned(i) ?< unsigned(pats(n));
    if v = "1-" then
      o(7) <= '1';
    end if;
    o(9) <= unsigned(i) ?= rotate_left(unsigned(pats(n)), 1);
    (w, x) := both(i(0));
    o(11) <= i ?= w;
    w := (others => std_ulogic'val(8));
    o(12) <= i ?= w;
    o(13) <= has(pats(n), i, n);
    o(14) <= r.f ?= pats(n);  -- Right, as r.f is the data
    o(8) <= i ?= r.g;  -- Right
    o(10) <= i ?= pats(n);  -- Right
  end process;
end architecture;
