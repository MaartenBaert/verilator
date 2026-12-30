-- DESCRIPTION: Verilator: VHDL that instantiates Verilog modules through component declarations
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package t_pkg is
  component foreign_bus is
    port (
      oe : in std_logic;
      d : in unsigned(3 downto 0);
      io : inout std_logic_vector(3 downto 0);
      seen : out std_logic_vector(0 to 3)
    );
  end component;
  component FOREIGN_MIDDLE is
    port (clk : in std_logic; d : in std_logic_vector(7 downto 0); q : out std_logic_vector(7 downto 0));
  end component;
end;

library ieee;
use ieee.std_logic_1164.all;

entity foreign_inner is
  port (clk : in std_logic; d : in std_logic_vector(7 downto 0); q : out std_logic_vector(7 downto 0));
end;
architecture rtl of foreign_inner is
begin
  process (clk)
  begin
    if rising_edge(clk) then
      q <= not d;
    end if;
  end process;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.t_pkg.all;

entity t is
end;

architecture test of t is
  component foreign_kinds is
    port (
      nibble : in unsigned(4 downto 1) := "0011";
      sum_a : in signed(7 downto 0);
      bits : in bit;
      vec : in bit_vector(1 to 8);
      up : in std_ulogic_vector(15 downto 8);
      y_up : out std_logic_vector(7 downto 0);
      y_vec : out unsigned(8 downto 1);
      y_sum : out signed(11 downto 0);
      y_bit : out std_ulogic;
      unused : out std_logic
    );
  end component;
  component foreign_clock is
    port (
      clk, rst : in std_logic;
      inner_q : in unsigned(3 downto 0);
      half, gated_rst : out std_logic;
      q : out unsigned(3 downto 0)
    );
  end component;
  component \foreign-Name\ is
    port (\in+1\ : in std_logic; \Y\ : out std_logic; \y\ : out std_logic);
  end component;
  component never_used is
    port (nothing : in std_logic);
  end component;

  signal clk, rst : std_logic := '0';
  signal half, gated_rst : std_logic;
  signal count, inner_q : unsigned(3 downto 0);
  signal a, b : unsigned(7 downto 0) := x"00";
  signal up : std_logic_vector(7 downto 0);
  signal vec : unsigned(7 downto 0);
  signal sum, sum2 : signed(11 downto 0);
  signal parity, inverted, same : std_logic;
  signal io : std_logic_vector(3 downto 0);
  type seen_t is array (0 to 2) of std_logic_vector(3 downto 0);
  signal seen : seen_t;
  signal oe : std_logic_vector(0 to 3) := "0000";
  signal q : std_logic_vector(7 downto 0);
begin
  -- An actual that is an expression or a conversion, and formals in parts
  u_kinds : foreign_kinds
    port map (
      nibble => b(3 downto 0),
      sum_a => signed(a),
      bits => to_bit(b(0)),
      vec(1 to 4) => to_bitvector(std_logic_vector(a(7 downto 4))),
      vec(5 to 8) => to_bitvector(std_logic_vector(a(3 downto 0))),
      up => std_ulogic_vector(a xor b),
      y_up(7 downto 6) => up(7 downto 6),
      y_up(5 downto 0) => up(5 downto 0),
      y_vec => vec,
      y_sum => sum,
      y_bit => parity,
      unused => open
    );
  -- The defaults of the component
  u_defaults : foreign_kinds
    port map (sum_a => signed(a), bits => '0', vec => x"00", up => x"00", y_sum => sum2);

  -- A clock and a reset from Verilog for VHDL, and back
  u_clock : foreign_clock port map (clk, rst, inner_q, half, gated_rst, count);
  process (half, gated_rst)
  begin
    if gated_rst = '1' then
      inner_q <= "0000";
    elsif rising_edge(half) then
      inner_q <= inner_q + 1;
    end if;
  end process;

  -- A bus with drivers in both languages
  g_bus : for i in 0 to 2 generate
    b_bus : block
    begin
      u_bus : component foreign_bus port map (oe(i), a(3 downto 0) + i, io, seen(i));
    end block;
  end generate;
  io <= std_logic_vector(b(3 downto 0)) when oe(3) = '1' else "ZZZZ";

  u_middle : component work.t_pkg.foreign_middle port map (clk, std_logic_vector(a), q);
  u_name : \foreign-Name\ port map (\in+1\ => a(0), \Y\ => inverted, \y\ => same);

  process
    type history_t is array (0 to 1) of unsigned(7 downto 0);
    variable last : history_t := (x"00", x"00");
    variable want_io : unsigned(3 downto 0);
    variable halves, want_inner, want_count : natural := 0;
  begin
    rst <= '1';
    wait for 1 ns;
    rst <= '0';
    for i in 0 to 199 loop
      a <= to_unsigned((i * 77 + 5) mod 256, 8);
      b <= to_unsigned((i * 43 + 9) mod 256, 8);
      oe <= "0000";
      oe(i mod 4) <= '1';
      if i = 100 then
        rst <= '1';
        want_inner := 0;
        want_count := 0;
        halves := 0;
      end if;
      wait for 1 ns;
      rst <= '0';
      wait for 1 ns;
      assert unsigned(up) = (a xor b) severity failure;
      assert vec = (a xor (7 downto 0 => b(0))) severity failure;
      assert sum = resize(signed(a) * signed('0' & b(3 downto 0)), 12) severity failure;
      assert sum2 = resize(signed(a) * 3, 12) severity failure;
      assert parity = (xor (a xor b)) severity failure;
      assert inverted = not a(0) and same = a(0) severity failure;
      want_io := b(3 downto 0) when i mod 4 = 3 else a(3 downto 0) + (i mod 4);
      assert unsigned(io) = want_io severity failure;
      for k in 0 to 2 loop
        assert unsigned(seen(k)) = not want_io severity failure;
      end loop;
      clk <= '1';
      halves := halves + 1;
      if halves mod 2 = 1 then
        want_count := (want_count + want_inner + 1) mod 16;
        want_inner := (want_inner + 1) mod 16;
      end if;
      wait for 1 ns;
      assert to_integer(count) = want_count severity failure;
      assert to_integer(inner_q) = want_inner severity failure;
      if i > 1 then
        assert unsigned(q) = last(0) severity failure;
      end if;
      last(0) := a;
      clk <= '0';
      wait for 1 ns;
    end loop;
    report "All checks passed";
    std.env.finish;
  end process;
end;
