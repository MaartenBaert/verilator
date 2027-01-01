-- DESCRIPTION: Verilator: Orderings in VHDL that are always true or false
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity sub is
  generic (
    LIMIT : natural
  );
  port (
    a : in  unsigned(3 downto 0);
    q : out std_logic_vector(4 downto 0);
    g : out std_logic
  );
end;

architecture rtl of sub is
  constant MAX : unsigned(3 downto 0) := to_unsigned(LIMIT, 4);

  function within(x, low : unsigned) return std_logic is
  begin
    if x >= low then
      return '1';
    end if;
    return '0';
  end;
begin
  -- No message: each of these has another value elsewhere
  process (all)
  begin
    q <= (others => '0');
    for i in 0 to 15 loop
      if a >= i and a <= 15 - i then
        q(0) <= not a(i mod 4);
      end if;
    end loop;
    if a > LIMIT then
      q(1) <= '1';
    end if;
    if std_logic_vector(a) <= std_logic_vector(MAX) then
      q(2) <= '1';
    end if;
    q(3) <= within(a, "0000");
    if minimum(a, "1111") = a and maximum(std_logic_vector(a), "0000") = "0001" then
      q(4) <= '1';
    end if;
  end process;
  g_i: for i in 0 to 1 generate
    g_0: if i = 0 generate
      g <= '1' when a >= i else '0';
    end generate;
  end generate;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
  port (
    a : in  unsigned(3 downto 0);
    q : out std_logic_vector(7 downto 0);
    p : out std_logic_vector(5 downto 0);
    r : out std_logic_vector(5 downto 0)
  );
end;

architecture rtl of t is
  type state_t is (IDLE, RUN, DONE, FAULT);
  signal state : state_t;
begin
  state <= state_t'val(to_integer(a(1 downto 0)));
  u_p: entity work.sub generic map (LIMIT => 15) port map (a => a, q => p(4 downto 0), g => p(5));
  u_r: entity work.sub generic map (LIMIT => 0) port map (a => a, q => r(4 downto 0), g => r(5));
  -- A message for each: true or false whatever the rest of the design is
  q(0) <= '1' when a >= 0 else '0';
  q(1) <= '1' when a < 0 else '0';
  q(2) <= '1' when a > 15 else '0';
  q(3) <= '1' when 2 ** 4 - 1 >= a else '0';
  q(4) <= '1' when a <= unsigned'("1111") else '0';
  q(5) <= '1' when std_logic_vector(a) < "0000" else '0';
  q(6) <= '1' when state > FAULT else '0';
  -- verilator lint_off UNSIGNED
  q(7) <= '1' when a >= 0 else '0';
  -- verilator lint_on UNSIGNED
end;
