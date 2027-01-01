-- DESCRIPTION: Verilator: VHDL test
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- A large value that is read several times is held in a temporary, before the statement that reads
-- it. So is the result of a function. That must not make a register read it without a clock edge.
entity t is
  port (clk, rst, en : in std_logic;
        x : in std_logic_vector(31 downto 0);
        q1, q2, q3, q4, q5, q6, q7 : out std_logic_vector(7 downto 0));
end entity;

architecture rtl of t is
  subtype byte is std_logic_vector(7 downto 0);
  signal a, b, c, d : byte := x"00";
  signal r : std_logic := '0';

  procedure reg(signal clk, rst : in std_logic; d : in byte; signal q : out byte) is
  begin
    if rst = '1' then
      q <= x"00";
    elsif rising_edge(clk) then
      q <= d xor (d sll 1) xor (d sll 2) xor (d srl 3) xor (d srl 1);
    end if;
  end procedure;

  function f(v : byte) return byte is
  begin
    if v(0) = '1' then
      return v xor (v sll 1);
    end if;
    return v;
  end function;

  function spread(v : byte) return byte is
  begin
    return v xor (v sll 1) xor (v sll 2) xor (v srl 3) xor (v srl 1);
  end function;

  function vote(v : byte) return std_logic is
  begin
    return (v(0) and v(1)) or (v(1) and v(2)) or (v(0) and v(2)) or (v(3) and v(4) and v(5));
  end function;
begin
  process (clk) begin
    if falling_edge(clk) then
      (d, c, b, a) <= x;
    end if;
  end process;

  -- None of these gives a message
  process (clk, rst) begin
    reg(clk, rst, ((a and not d) or (b and d)) xor c xor (a sll 1), q1);
  end process;
  process (clk, rst) begin
    reg(clk, rst, f(a), q2);
  end process;
  process (clk, rst) begin  -- The division is only needed at the edge
    reg(clk, rst, std_logic_vector(unsigned(a) / unsigned(b or x"01")), q3);
  end process;
  process (clk, rst)
    variable v : byte;
  begin
    v := f(a xor b);
    if rst = '1' then
      q4 <= x"00";
    elsif rising_edge(clk) and v(1) = '0' then
      q4 <= v;
    end if;
  end process;
  process (clk, rst) begin
    if rst = '1' then
      q5 <= x"00";
    elsif f(c)(2) = '1' then
      if rising_edge(clk) then
        q5 <= f(d);
      end if;
    end if;
  end process;

  -- The reset has its value from the start, which follows from those of a, b, c and d
  r <= vote(((a and not d) or (b and d)) xor c xor (a sll 1));
  process (clk, r) begin
    if r = '1' then
      q6 <= x"00";
    elsif rising_edge(clk) then
      q6 <= d;
    end if;
  end process;

  -- Here the value does count without an edge, and makes a latch
  process (clk, en) begin
    if en = '1' then
      q7 <= spread(((a and not d) or (b and d)) xor c xor (a sll 1));
    elsif rising_edge(clk) then
      q7 <= d;
    end if;
  end process;
end architecture;
