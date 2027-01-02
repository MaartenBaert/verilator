-- DESCRIPTION: Verilator: VHDL records and arrays become separate variables
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2027 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
package t_types is
  subtype byte is unsigned(7 downto 0);
  type bytes is array (natural range <>) of byte;
  type words is array (0 to 1) of bytes(0 to 3);
  type flags is record
    valid : std_logic;
    last  : boolean;
    kind  : integer range 0 to 7;
  end record;
  type bus_t is record
    req  : std_logic;
    data : byte;
    ack  : std_logic;
    sum  : byte;
  end record;
  type state is record
    f     : flags;
    count : byte;
    mem   : bytes(3 downto 0);
    grid  : words;
    shift : unsigned(69 downto 0);
  end record;
  constant start : state := (f => ('0', false, 5), count => x"03", mem => (others => x"a5"),
                             grid => (0 => (0 => x"11", others => x"22"), 1 => (others => x"33")),
                             shift => (0 => '1', others => '0'));
  type half is record
    en : std_logic;
    v  : std_logic_vector(3 downto 0);
  end record;
end;

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.t_types.all;
entity responder is
  port (b_i : in bus_t; ack : out std_logic; sum : out byte);
end;
architecture a of responder is
begin
  ack <= b_i.req;
  sum <= b_i.data + 1;
end;

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.t_types.all;
entity t is
  port (clk : in std_logic);
end;
architecture a of t is
  signal rst    : std_logic := '1';
  signal x      : byte := x"00";
  signal step   : natural := 0;
  -- Logic that reads some parts to compute others, which is no loop
  signal b      : bus_t;
  signal chain  : bytes(0 to 7);
  signal nest   : words;
  signal f      : flags;
  signal b2, b3 : bus_t;
  -- Registers in the style with two processes, with a memory in the record
  signal r, rin : state := start;
  signal old    : state := start;
  -- What these have to be
  signal rcount : byte := x"03";
  signal rmem   : bytes(0 to 3) := (others => x"a5");
  signal rshift : unsigned(69 downto 0) := (0 => '1', others => '0');
  -- One field has a tristate driver
  signal h      : half := ('0', "0000");
  function swap(s : flags) return flags is
    variable v : flags := s;
  begin
    v.valid := not s.valid; v.kind := 7 - s.kind;
    return v;
  end;
begin
  process (clk) begin
    if rising_edge(clk) then
      step <= step + 1;
      x <= x + 37;
      rst <= '0';
      if step = 77 then rst <= '1'; end if;
      if step = 99 then std.textio.write(std.textio.output, "*-* All Finished *-*" & LF); end if;
    end if;
  end process;

  b.req <= x(0);
  b.data <= x xor x"5a";
  u_responder : entity work.responder port map (b_i => b, ack => b.ack, sum => b.sum);

  chain(0) <= x;
  g_chain : for i in 1 to 7 generate
    chain(i) <= (chain(i - 1)(6 downto 0) & chain(i - 1)(7)) xor to_unsigned(i, 8);
  end generate;

  process (all) begin
    nest(0)(0) <= x;
    for i in 1 to 3 loop nest(0)(i) <= nest(0)(i - 1) + 1; end loop;
  end process;
  process (all) begin
    for i in 0 to 3 loop nest(1)(3 - i) <= nest(0)(i) + nest(0)(3); end loop;
  end process;

  process (all) begin
    f.valid <= x(1);
    f.kind <= to_integer(x(4 downto 2));
    f.last <= f.valid = '1' and f.kind > 3;
  end process;

  b2 <= b;
  b3 <= (b2.req, b2.sum, b2.ack, b2.data) when x(7) = '1' else b2;

  process (all)
    variable v : state;
  begin
    v := r;
    v.count := r.count + 1;
    v.mem(to_integer(r.count(1 downto 0))) := x;
    v.grid(1) := r.grid(0);
    v.grid(0)(3) := x;
    v.shift := r.shift(68 downto 0) & r.shift(69);
    v.f := swap(r.f);
    v.f.last := r = old;
    if rst = '1' then v := start; end if;
    rin <= v;
  end process;
  process (clk) begin
    if rising_edge(clk) then
      r <= rin; old <= r;
      if rst = '1' then
        rcount <= x"03"; rmem <= (others => x"a5"); rshift <= (0 => '1', others => '0');
      else
        rcount <= rcount + 1; rmem(3 - to_integer(rcount(1 downto 0))) <= x; rshift <= rotate_left(rshift, 1);
      end if;
    end if;
  end process;

  process (all) begin
    h.en <= 'Z';
    if x(0) = '1' then h.en <= x(1); end if;
  end process;
  process (clk) begin
    if rising_edge(clk) then h.v <= std_logic_vector(x(3 downto 0)); end if;
  end process;

  process (clk)
    variable c : byte;
  begin
    if falling_edge(clk) then
      assert b.ack = x(0) and b.sum = (x xor x"5a") + 1 report "b" severity failure;
      assert b2.data = b.data and b2.sum = b.sum and b3.req = b.req report "b2" severity failure;
      if x(7) = '1' then assert b3.data = b.sum and b3.sum = b.data report "b3" severity failure; end if;
      c := x;
      for i in 1 to 7 loop c := rotate_left(c, 1) xor to_unsigned(i, 8); end loop;
      assert chain(7) = c report "chain" severity failure;
      for i in 0 to 3 loop
        assert nest(0)(i) = x + i and nest(1)(i) = x + 3 - i + x + 3 report "nest" severity failure;
      end loop;
      assert f.last = (x(1) = '1' and x(4) = '1') report "f" severity failure;
      assert r.count = rcount and r.shift = rshift report "r" severity failure;
      for i in 0 to 3 loop assert r.mem(i) = rmem(3 - i) report "mem" severity failure; end loop;
      assert r.f.kind = 5 or r.f.kind = 2 report "kind" severity failure;
      if x(0) = '1' then assert h.en = x(1) report "h" severity failure;
      else assert h.en /= '1' report "h" severity failure; end if;
    end if;
  end process;
end;
