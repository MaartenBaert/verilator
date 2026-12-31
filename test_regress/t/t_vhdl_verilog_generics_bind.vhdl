-- DESCRIPTION: Verilator: binds to an entity of which Verilog sets the generics
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity \TOP.sub\ is
  generic (
    \TOP.width\ : positive := 2;
    width : positive := 1
  );
  port (value : out std_logic_vector(7 downto 0));
end entity;

architecture other of \TOP.sub\ is
  signal inner : std_logic_vector(7 downto 0);
begin
  inner <= x"22";
  value <= x"7f";
end architecture;

architecture rtl of \TOP.sub\ is
  signal inner : std_logic_vector(7 downto 0);
begin
  inner <= x"22";
  value <= std_logic_vector(to_unsigned(\TOP.width\ * 10 + width, 8));
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity observer is
  generic (twice : boolean := false);
  port (Value : in std_logic_vector(7 downto 0));
end entity;

architecture rtl of observer is
begin
  process
  begin
    wait for 1 ns;
    assert twice report "The generic is not set" severity failure;
    case to_integer(unsigned(Value)) is
      when 34 | 27 | 21 | 81 | 127 => null;
      when others => report "Another value" severity failure;
    end case;
    wait;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;

entity inner_top is
end entity;

architecture rtl of inner_top is
  signal value : std_logic_vector(7 downto 0);
begin
  u : entity work.\TOP.sub\(other) port map (value);
end architecture;
