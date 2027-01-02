-- DESCRIPTION: Verilator: VHDL without a single synthesized behavior
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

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
use ieee.numeric_std.all;

entity t is
  port (
    clk, clk2, rst, en, sel : in std_logic;
    a, b : in unsigned(3 downto 0);
    addr, addr2 : in unsigned(1 downto 0);
    q_loop, q_loops, q_clash, q_ram, q_swap : out unsigned(3 downto 0);
    q_both, q_count, q_two, q_never, q_and, q_short : out std_logic;
    q_calls, q_index, q_nested, q_local : out unsigned(3 downto 0);
    q_set, q_set2, q_kept, q_while, q_deep, q_copies : out std_logic;
    q_default, q_exit : out unsigned(3 downto 0);
    q_held : out std_logic_vector(1 downto 0));
end;

architecture a of t is
  type memory_t is array (0 to 3) of unsigned(3 downto 0);
  type rec_t is record
    f, g : unsigned(3 downto 0);
  end record;
  signal x, y : rec_t;
  signal two : std_logic_vector(1 downto 0);
  signal clash : unsigned(3 downto 0);
  signal loops : unsigned(3 downto 0);
  signal held : std_logic_vector(1 downto 0);
  signal again : std_logic;
  signal lane, copied, held_copy : std_logic;
  shared variable ram, swap : memory_t;
begin
  -- Field g depends on itself through two processes, field f does not
  process (all)
    variable v : rec_t;
  begin
    v := y;
    v.f := a;
    x <= v;
  end process;
  process (all) begin
    y.f <= b;
    y.g <= x.f;
    if en = '1' then
      y.g <= x.g + 1;
    end if;
  end process;
  q_loop <= y.g;

  -- A control is an input too
  process (all) begin
    loops <= a;
    if loops(3) = '1' then
      loops <= b;
    end if;
  end process;
  q_loops <= loops;

  -- Registers on more than one edge
  process (clk) begin
    if rising_edge(clk) then
      q_both <= a(0);
    elsif falling_edge(clk) then
      q_both <= a(1);
    end if;
  end process;
  process (clk)
    variable count : unsigned(3 downto 0) := "0000";
  begin
    if clk'event then
      count := count + 1;
    end if;
    q_count <= count(3);
  end process;
  process (clk, clk2, rst) begin
    if rst = '1' then
      two <= "00";
    else
      if rising_edge(clk) then
        two(0) <= a(0);
        two(1) <= a(1);
      end if;
      if rising_edge(clk2) then
        two(1) <= b(1);
      end if;
    end if;
  end process;
  q_two <= two(0) xor two(1);
  process (clk, clk2) begin
    if rising_edge(clk) and rising_edge(clk2) then
      q_never <= a(0);
    end if;
  end process;

  -- A driver that never releases, and another one
  clash <= a;
  clash <= b when en = '1' else "ZZZZ";
  q_clash <= clash;

  -- Memories in which the order of two processes decides
  process (clk) begin
    if rising_edge(clk) then
      ram(to_integer(addr)) := a;
    end if;
  end process;
  process (clk) begin
    if rising_edge(clk) then
      q_ram <= ram(to_integer(addr2));
    end if;
  end process;
  process (clk) begin
    if rising_edge(clk) then
      swap(0) := a;
    end if;
  end process;
  process (clk2) begin
    if rising_edge(clk2) then
      q_swap <= swap(0);
    end if;
  end process;

  -- Operands with effects
  process (clk)
    variable n : unsigned(3 downto 0) := "0000";
    impure function next_n return unsigned is
    begin
      n := n + 1;
      return n;
    end;
    impure function peek_n return unsigned is
    begin
      return n;
    end;
    impure function deeper return unsigned is
    begin
      return next_n + 1;
    end;
    impure function is_odd return boolean is
    begin
      n := n + 1;
      return n(0) = '1';
    end;
    procedure add(signal o : out unsigned; l, r : in unsigned) is
      variable first : unsigned(3 downto 0) := l + next_n;
    begin
      o <= first + r;
    end;
  begin
    if rising_edge(clk) then
      q_calls <= next_n - next_n;
      q_index(to_integer(peek_n(1 downto 0))) <= next_n(0);
      add(q_nested, peek_n, deeper);
      q_local <= (others => peek_n(0));
      q_local(1 downto 0) <= (next_n(0), n(0));
      q_and <= '0';
      if en = '1' and is_odd then
        q_and <= '1';
      end if;
      q_short <= '1' when is_odd or is_odd else '0';
    end if;
  end process;

  -- An asynchronous level in the condition of an edge does not hide the edge
  process (clk, rst, sel) begin
    if rst = '1' or rising_edge(clk) or falling_edge(clk) then
      q_set <= '1';
    elsif sel = '1' then
      q_set <= '0';
    end if;
  end process;
  process (clk, clk2, rst, sel) begin
    if rst = '1' or rising_edge(clk) or rising_edge(clk2) then
      q_set2 <= '1';
    elsif sel = '1' then
      q_set2 <= '0';
    end if;
  end process;
  process (clk, rst, en, sel) begin
    if rst = '1' or rising_edge(clk) then
      q_kept <= en;
    else
      q_kept <= sel;
    end if;
  end process;

  -- A driver that releases one bit holds the other one
  held <= sel & 'Z';
  held(1) <= '1' when en = '1' else 'Z';
  q_held <= held;

  -- Each time around the loop, the signal still has its old value
  process (all)
    variable n : natural range 0 to 4;
  begin
    again <= en;
    n := 0;
    while n < 4 loop
      again <= not again;
      n := n + 1;
    end loop;
  end process;
  q_while <= again;

  -- An effect of a subprogram inside a subprogram
  process (clk)
    variable n : unsigned(3 downto 0) := "0000";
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
      q_deep <= n(3) xor next_odd;
    end if;
  end process;

  -- Two instances of an entity: one copies what may be released, and one what is always driven
  lane <= a(0) when en = '1' else 'Z';
  u_copied : entity work.copy_cell port map (lane, copied);
  u_held : entity work.copy_cell port map (a(1), held_copy);
  copied <= b(0) when en = '0' else 'Z';
  held_copy <= b(1) when en = '0' else 'Z';
  q_copies <= copied xor held_copy;

  -- A default with an effect that the call uses, also of a pure function
  process (clk)
    variable n : unsigned(3 downto 0) := "0000";
    impure function next_n return unsigned is
    begin
      n := n + 1;
      return n;
    end;
    function given(x : unsigned := next_n) return unsigned is
    begin
      return x;
    end;
  begin
    if rising_edge(clk) then
      q_default <= n - given;
    end if;
  end process;

  -- In a loop that only an exit ends
  process (clk)
    variable i : natural range 0 to 3;
  begin
    if rising_edge(clk) or falling_edge(clk) then
      i := 0;
      loop
        q_exit(i) <= a(i);
        exit when i = 3;
        i := i + 1;
      end loop;
    end if;
  end process;
end;
