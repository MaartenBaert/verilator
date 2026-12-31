-- DESCRIPTION: Verilator: VHDL that simulates as synthesized gives no message
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity pad_cell is
  port (io : inout std_logic; en, d : in std_logic; q : out std_logic);
end;
architecture a of pad_cell is
begin
  io <= d when en = '1' else 'Z';
  q <= io;
end;

library ieee;
use ieee.std_logic_1164.all;

entity copy_cell is
  port (i : in std_logic; o : out std_logic);
end;
architecture a of copy_cell is
begin
  o <= i;
end;

library ieee;
use ieee.std_logic_1164.all;

entity copy_pair is
  port (i : in std_logic_vector(1 downto 0); o : out std_logic_vector(1 downto 0));
end;
architecture a of copy_pair is
begin
  u_low : entity work.copy_cell port map (i(0), o(0));
  u_high : entity work.copy_cell port map (i(1), o(1));
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (
    clk, clk2, rst, en, sel : in std_logic;
    a, b : in unsigned(3 downto 0);
    addr, addr2 : in unsigned(1 downto 0);
    pad : inout std_logic;
    q_ready, q_valid, q_carry, q_part, q_pads : out std_logic;
    q_ddr, q_set, q_while, q_deep : out std_logic;
    q_bits, q_copies : out std_logic_vector(1 downto 0);
    q_given : out unsigned(3 downto 0);
    q_sum, q_mem, q_mem2, q_port, q_port2, q_calls, q_file : out unsigned(3 downto 0));
end;

architecture a of t is
  type rec_t is record
    valid, ready : std_logic;
    data : unsigned(3 downto 0);
  end record;
  type memory_t is array (0 to 3) of unsigned(3 downto 0);

  impure function start_values return memory_t is
    variable result : memory_t;
  begin
    for i in result'range loop
      result(i) := to_unsigned(i * 3, 4);
    end loop;
    return result;
  end;

  signal x, y : rec_t;
  signal ready, grant : std_logic;
  signal carry : std_logic_vector(4 downto 0);
  signal rise, fall : std_logic;
  signal mem : memory_t;
  shared variable ram : memory_t := start_values;
  constant rom : memory_t := start_values;
  signal wire_or : std_logic;
  signal bits : std_logic_vector(1 downto 0);
  signal stage : std_logic;
  signal lane, copies : std_logic_vector(1 downto 0);
  signal released : std_logic := 'Z';
begin
  -- Two processes that use fields of each other, but no field depends on itself
  process (all)
    variable v : rec_t;
  begin
    v := y;
    v.valid := en;
    v.data := a;
    x.valid <= v.valid;
    x.data <= v.data;
    x.ready <= y.ready and sel;
  end process;
  process (all)
    variable v : rec_t;
  begin
    v.ready := en;
    v.valid := x.valid;
    v.data := x.data + b;
    if x.valid = '0' then
      v.data := (others => '0');
    end if;
    y <= v;
  end process;
  q_valid <= y.valid;
  q_ready <= x.ready;
  q_sum <= y.data;

  -- One process computes two things that do not depend on each other
  process (all) begin
    ready <= en or sel;
    grant <= '0';
    if q_part = '1' then
      grant <= en;
    end if;
  end process;
  q_part <= ready and sel;

  -- A chain through one vector
  process (all) begin
    carry(0) <= en;
    for i in 0 to 3 loop
      carry(i + 1) <= (a(i) and b(i)) or (carry(i) and (a(i) xor b(i)));
    end loop;
  end process;
  q_carry <= carry(4) xor grant;

  -- A register for each edge, in one process
  process (clk) begin
    if rising_edge(clk) then
      rise <= a(0);
    elsif falling_edge(clk) then
      fall <= a(1);
    end if;
  end process;
  q_ddr <= rise when clk = '1' else fall;

  -- Memories with two ports, each on its clock
  process (clk, clk2) begin
    if rising_edge(clk) then
      if en = '1' then
        mem(to_integer(addr)) <= a;
      end if;
      q_mem <= mem(to_integer(addr));
    end if;
    if rising_edge(clk2) then
      if sel = '1' then
        mem(to_integer(addr2)) <= b;
      end if;
      q_mem2 <= mem(to_integer(addr2));
    end if;
  end process;
  process (clk) begin
    if rising_edge(clk) then
      if en = '1' then
        ram(to_integer(addr)) := a;
      end if;
      q_port <= ram(to_integer(addr));
    end if;
  end process;
  process (clk2) begin
    if rising_edge(clk2) then
      if sel = '1' then
        ram(to_integer(addr2))(1 downto 0) := b(1 downto 0);
      end if;
      q_port2 <= ram(to_integer(addr2));
    end if;
  end process;

  -- A constant that a function computes is not an input
  process (addr) begin
    q_file <= rom(to_integer(addr));
  end process;

  -- Drivers that release a signal
  wire_or <= a(0) when en = '1' else 'Z';
  wire_or <= a(1) when sel = '1' else 'Z';
  u_pad0 : entity work.pad_cell port map (pad, en, a(2), open);
  u_pad1 : entity work.pad_cell port map (pad, sel, wire_or, q_pads);

  -- One call with an effect in each statement, or calls whose effects are apart
  process (clk)
    variable n, m : unsigned(3 downto 0) := "0000";
    impure function next_n return unsigned is
    begin
      n := n + 1;
      return n;
    end;
    impure function next_m return unsigned is
    begin
      m := m + 3;
      return m;
    end;
  begin
    if rising_edge(clk) then
      if rst = '1' then
        n := "0000";
        m := "0000";
      else
        q_calls <= (next_n xor next_m) + a;
      end if;
    end if;
  end process;

  -- A register with an asynchronous set in the condition of its edge
  process (clk, rst, sel) begin
    if rst = '1' or rising_edge(clk) then
      q_set <= '1';
    elsif sel = '1' then
      q_set <= '0';
    end if;
  end process;

  -- Drivers that hold different bits
  bits <= 'Z' & a(0);
  bits(1) <= a(2) when en = '0' else 'Z';
  bits(1) <= a(1) when en = '1' else released;
  q_bits <= bits;

  -- A copy of a signal releases what that releases, also through the ports of an entity that has
  -- other copies
  process (all) begin
    lane <= "ZZ";
    copies(0) <= 'Z';
    if en = '1' then
      lane(0) <= a(0);
      copies(0) <= a(1);
    end if;
  end process;
  lane(1) <= a(2);
  u_copy : entity work.copy_pair port map (i => lane, o(0) => copies(1), o(1) => q_copies(1));
  copies(1) <= b(0) when en = '0' else 'Z';
  copies(0) <= b(1) when en = '0' else 'Z';
  q_copies(0) <= copies(0) xor copies(1);

  -- A loop of the program that computes a variable is no loop of the logic
  process (all)
    variable v : std_logic;
    variable n : natural range 0 to 4;
  begin
    v := en;
    stage <= '0';
    q_while <= '0';
    n := 0;
    while n < 4 loop
      stage <= v;
      q_while <= stage;
      v := not v;
      n := n + 1;
    end loop;
  end process;

  -- An effect of a subprogram inside a subprogram on something else
  process (clk)
    variable n, m : unsigned(3 downto 0) := "0000";
    impure function next_odd return std_logic is
      procedure advance is
      begin
        n := n + 1;
      end;
    begin
      advance;
      return n(0);
    end;
  begin
    if rising_edge(clk) then
      m := m + 3;
      q_deep <= m(3) xor next_odd;
    end if;
  end process;

  -- A default that a call does not use
  process (clk)
    variable n : unsigned(3 downto 0) := "0000";
    impure function next_n return unsigned is
    begin
      n := n + 1;
      return n;
    end;
    impure function given(x : unsigned := next_n) return unsigned is
    begin
      return x;
    end;
  begin
    if rising_edge(clk) then
      q_given <= n - given(a);
      n := n + 3;
    end if;
  end process;
end;
