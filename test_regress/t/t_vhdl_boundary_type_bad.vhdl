-- DESCRIPTION: Verilator: types of VHDL that Verilog cannot use, and names in a bind that it cannot tell apart
--
-- This file ONLY is placed under the Creative Commons Public Domain.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: CC0-1.0

library ieee;
use ieee.std_logic_1164.all;

package shapes is
  type words is array (0 to 3) of std_logic_vector(7 downto 0);
  type pair is record
    a, b : std_logic;
  end record;
  type state is (idle, run);
end package;

library ieee;
use ieee.std_logic_1164.all;
use work.shapes.all;

entity Target is
  generic (n : natural := 1);
  port (
    clk : in std_logic;
    mem : out words
  );
end entity;

architecture rtl of Target is
  signal data : words := (others => x"5a");
  signal both : pair := ('0', '1');
  signal now_in : state := run;
  signal letter : character := 'a';
  signal delay : time := 3 ns;
  signal plain : std_logic := '1';
begin
  mem <= data;
  Check : process (clk) begin
  end process;
end architecture;
