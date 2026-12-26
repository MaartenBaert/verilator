-- DESCRIPTION: Verilator: VHDL open string and integer_vector ports, and converted parts of a port
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The actual gives the range of a predefined array type too

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity msg is port (s : in string; v : in integer_vector; b : in boolean_vector;
hd : out character; n, m : out integer; sg : out std_logic_vector(7 downto 0)); end entity;
architecture a of msg is begin hd <= s(s'left); n <= s'length + 100 * s'left;
m <= v(v'high) + v'length * 1000 + boolean'pos(b(b'right)) * 100; sg <= x"a5"; end architecture;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity t is end entity;
architecture a of t is signal s : string(3 to 7) := "hello"; signal c : character;
signal n, m : integer; signal iv : integer_vector(4 downto 2) := (7, 8, 9);
signal hi, lo : signed(3 downto 0); signal u : unsigned(7 downto 0);
begin
  u1 : entity work.msg port map (s, iv, (false, true), c, n, m, signed(sg(7 downto 4)) => hi,
    signed(sg(3 downto 0)) => lo);
  u2 : entity work.msg port map (s => "ab", v => (1 to 1 => 5), b => (0 to 0 => false), hd => open,
    n => open, m => open, unsigned(sg) => u);
  process variable y : integer_vector(1 to 2); begin wait for 1 ns; y := (8, 9);
    assert c = 'h' and n = 305 and m = 3107 and hi = "1010" and lo = "0101" and u = x"a5"
      and y = (8, 9) report integer'image(m) severity failure; report "done"; wait; end process;
end architecture;
