-- DESCRIPTION: Verilator: VHDL FIFO with side bits of width 0 and 3
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- A record element, a function and a register without bits

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity fifo is generic (dw, uw, depth : natural); port (clk, rst, wr, rd : in std_logic;
d : in std_logic_vector(dw - 1 downto 0); u : in std_logic_vector(uw - 1 downto 0);
q : out std_logic_vector(dw - 1 downto 0); uq : out std_logic_vector(uw - 1 downto 0);
empty : out boolean); end entity;
architecture a of fifo is
  type t is record d : std_logic_vector(dw - 1 downto 0); u : std_logic_vector(uw - 1 downto 0);
  end record;
  type m is array (natural range <>) of t;
  function init return t is variable r : t; begin r.d := (others => '0'); r.u := (others => '0');
  return r; end;
  function pack(x : t) return std_logic_vector is
    variable v : std_logic_vector(uw + dw - 1 downto 0) := x.u & x.d; begin return v; end;
  function unpack(x : std_logic_vector(dw + uw - 1 downto 0)) return t is variable r : t;
  begin r.d := x(dw - 1 downto 0); r.u := x(dw + uw - 1 downto dw); return r; end;
  signal mem : m(0 to depth - 1) := (others => init);
  signal w, r : natural range 0 to depth - 1 := 0; signal cnt : natural := 0;
  signal pipe : std_logic_vector(uw - 1 downto 0);
begin
  process (clk, rst) begin
    if rst = '1' then w <= 0; r <= 0; cnt <= 0; pipe <= (others => '0');
    elsif rising_edge(clk) then
      pipe <= u;
      if wr = '1' then mem(w) <= unpack(u & d); w <= (w + 1) mod depth; end if;
      if rd = '1' then r <= (r + 1) mod depth; end if;
      if wr = '1' and rd = '0' then cnt <= cnt + 1;
      elsif wr = '0' and rd = '1' then cnt <= cnt - 1; end if;
    end if;
  end process;
  empty <= cnt = 0; q <= mem(r).d;
  uq <= pack(mem(r))(uw + dw - 1 downto dw) when true else pipe(uw - 1 downto 0);
end architecture;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity t is end entity;
architecture a of t is
  signal clk, rst, wr, rd : std_logic := '0';
  signal d, q, q3 : std_logic_vector(7 downto 0) := x"00";
  signal u0, uq0 : std_logic_vector(-1 downto 0);
  signal u3, uq3 : std_logic_vector(2 downto 0) := "101"; signal e, e3 : boolean;
begin
  f0 : entity work.fifo generic map (8, 0, 4) port map (clk, rst, wr, rd, d, u0, q, uq0, e);
  f3 : entity work.fifo generic map (8, 3, 4) port map (clk, rst, wr, rd, d, u3, q3, uq3, e3);
  process begin
    rst <= '1'; wait for 1 ns; rst <= '0'; wr <= '1';
    for i in 1 to 3 loop d <= std_logic_vector(to_unsigned(i * 17, 8));
    u3 <= std_logic_vector(to_unsigned(i, 3)); wait for 1 ns; clk <= '1'; wait for 1 ns;
    clk <= '0'; end loop;
    wr <= '0'; rd <= '1'; wait for 1 ns;
    for i in 1 to 3 loop
      assert q = std_logic_vector(to_unsigned(i * 17, 8)) and q3 = q
        and uq3 = std_logic_vector(to_unsigned(i, 3)) and not e severity failure;
      wait for 1 ns; clk <= '1'; wait for 1 ns; clk <= '0'; wait for 1 ns;
    end loop;
    assert e and e3 severity failure; report "done"; wait;
  end process;
end architecture;
