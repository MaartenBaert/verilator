-- DESCRIPTION: Verilator: what the run-time checks of VHDL read does not change the design
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
package p is
  function s(v : std_logic_vector(63 downto 0); i : natural) return signed;
  function sum(v : std_logic_vector(63 downto 0)) return signed;
end;
package body p is
  function s(v : std_logic_vector(63 downto 0); i : natural) return signed is
  begin
    return resize(signed(v(8 * i + 7 downto 8 * i)), 12);
  end;
  function sum(v : std_logic_vector(63 downto 0)) return signed is
  begin
    return s(v, 0) + s(v, 1) + s(v, 2) + s(v, 3) + s(v, 4) + s(v, 5) + s(v, 6) + s(v, 7);
  end;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.p.all;
-- A large operand beside the edge: registers
entity enables is
  port (clk, rst, en : in std_logic; x : in std_logic_vector(63 downto 0);
      q : out std_logic_vector(1 to 4));
end;
architecture a of enables is
begin
  process (clk, rst) begin
    if rst = '1' then
      q(1) <= '0';
    elsif rising_edge(clk) and resize(sum(x), 8) > 2 then
      q(1) <= en;
    end if;
  end process;
  process (clk, rst) begin
    if rst = '1' then
      q(2) <= '0';
    elsif rising_edge(clk) and x(to_integer(sum(x))) = '1' then
      q(2) <= en;
    end if;
  end process;
  process (clk, rst) begin
    if rst = '1' then
      q(3) <= '0';
    elsif rising_edge(clk) and x(to_integer(sum(x)) + 1 downto to_integer(sum(x))) = "10" then
      q(3) <= en;
    end if;
  end process;
  q(4) <= '0' when rst = '1' else en when rising_edge(clk) and resize(sum(x), 8) > 2;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.p.all;
-- As the reset: a register with an asynchronous reset
entity reset is
  port (clk, rst : in std_logic; x : in std_logic_vector(63 downto 0); q : out std_logic);
end;
architecture a of reset is
begin
  process (clk, x) begin
    if resize(sum(x), 4) > 2 then
      q <= '0';
    elsif rising_edge(clk) then
      q <= x(1);
    end if;
  end process;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.p.all;
-- As an asynchronous load: an audit warning
entity load is
  port (clk, rst : in std_logic; x : in std_logic_vector(63 downto 0); q : out signed(3 downto 0));
end;
architecture a of load is
  signal r : signed(3 downto 0);
begin
  process (clk, rst) begin
    if rst = '1' then
      r <= resize(sum(x), 4);
    elsif rising_edge(clk) then
      r <= r + 1;
    end if;
  end process;
  q <= r;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
-- Calls that elaboration evaluates, with an index out of range
entity calls is
  port (x : in std_logic_vector(7 downto 0); y : out std_logic_vector(1 to 4));
end;
architecture a of calls is
  function table(i : integer) return std_logic is
    constant v : std_logic_vector(3 downto 0) := "0101";
  begin
    return v(i);
  end;
  function dead(n : integer) return std_logic is
    constant v : std_logic_vector(5 downto 0) := "101101";
    constant W : integer := 6;
    variable l : std_logic_vector(2 downto 0) := "010";
    variable k : integer := 0;
  begin
    for i in 0 to n loop
      if v(i) = '1' then
        k := k + 1;
      end if;
    end loop;
    if k = 0 then
      l := v(W + 2 downto W);  -- Never runs
    end if;
    return l(1);
  end;
  function width(n : integer) return std_logic is
    constant v : std_logic_vector(7 downto 0) := "01011010";
    variable k : integer := n;
    variable r : std_logic := '0';
  begin
    while k > 2 loop
      r := r xor v(k);
      k := k - 1;
    end loop;
    return r xor (xor v(k downto 0));
  end;
  function recursive(a : std_logic_vector) return std_logic_vector is
    variable v : std_logic_vector(a'length - 1 downto 0) := a;
  begin
    if a'length = 1 then
      return a;
    end if;
    if v(a'length) = '1' then
      return recursive(v(a'length - 1 downto 1)) & '0';
    end if;
    return '1' & recursive(v(a'length - 1 downto 1));
  end;
  constant R : std_logic_vector(3 downto 0) := recursive("1011");
begin
  y(1) <= x(0) xor table(4);
  y(2) <= x(0) xor dead(6);
  y(3) <= x(0) xor width(9);
  y(4) <= x(0) xor R(0);
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
-- Variables that keep a value: a message names the first one of the source
entity keeps is
  port (x : in std_logic_vector(7 downto 0); y : out std_logic_vector(7 downto 0));
end;
architecture a of keeps is
begin
  process (all)
    variable first, second, third, fourth : std_logic_vector(7 downto 0);
    variable i : integer range 0 to 7;
  begin
    i := to_integer(unsigned(x(2 downto 0)));
    fourth(i) := third(7 - i);
    third(i) := second(7 - i);
    second(i) := first(7 - i);
    first(i) := x(7 - i);
    y <= fourth;
  end process;
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
-- A parameter that only a check still reads after the actual has changed
entity copies is
  port (clk : in std_logic; x : in std_logic_vector(7 downto 0);
      y : out std_logic_vector(3 downto 0));
end;
architecture a of copies is
begin
  process (clk)
    variable k : integer range 0 to 15 := 0;
    procedure step(i : in integer; n : out integer; q : out std_logic) is
    begin
      q := x(i mod 8);
      n := (i + 1) mod 16;
    end;
    variable b : std_logic;
  begin
    if rising_edge(clk) then
      step(k, k, b);
      y <= (others => b xor x(k mod 8));
    end if;
  end process;
end;

-- No lint warnings about a check: only that of q(0) reads 'u' at an edge, where 'u' is also a
-- reset (SYNCASYNCNET), and the minimum has a comparison that is always false (UNSIGNED)
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity linted is
  port (clk, d : in std_logic; u : in unsigned(3 downto 0); v : in std_logic_vector(7 downto 0);
        q : out std_logic_vector(3 downto 0));
end;
architecture a of linted is
begin
  process (clk)
  begin
    if rising_edge(clk) then
      q(0) <= v(to_integer(u) downto 0)(0);
    end if;
  end process;
  process (clk, u)
  begin
    if u(0) = '1' then
      q(1) <= '0';
    elsif rising_edge(clk) then
      q(1) <= d;
    end if;
  end process;
  q(2) <= xor u;
  q(3) <= v(to_integer(minimum(u, "0000")) + 2);
end;
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
-- Indexes whose value comes with the report of an error, which is the design's: a division by a
-- value that could be zero, also within another one
entity divides is
  port (clk : in std_logic; x : in std_logic_vector(63 downto 0); q : out std_logic_vector(1 to 5));
end;
architecture a of divides is
  signal u : natural range 0 to 7;
  signal v : natural range 0 to 3;
begin
  u <= to_integer(unsigned(x(6 downto 4)));
  v <= to_integer(unsigned(x(9 downto 8)));
  q(1) <= x(0) when x(2) = '1' else x(u mod (v + 62));
  q(2) <= x(0) when u mod (v + 3) = 2 else x(v + 62);
  process begin
    wait until rising_edge(clk) and x(u mod (v + 62)) = '1';
    q(3) <= x(0);
  end process;
  process (clk) begin
    if rising_edge(clk) then
      q(4) <= x(60 / (v / (u + 1)));
    end if;
  end process;
  q(5) <= x(63 downto u / (v / (u + 1)))(40);
end;
