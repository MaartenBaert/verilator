-- DESCRIPTION: Verilator: aliases of predefined functions and of unconstrained types
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

package p is
  alias logic is std_ulogic;
  alias logic_vec is std_ulogic_vector;
  alias to_int is to_integer [unsigned return natural];
  alias fit is resize [unsigned, natural return unsigned];
end package;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.p.all;

entity t is end entity;

architecture rtl of t is
  alias text is to_string [logic return string];
  alias hex is to_hex_string [logic_vec return string];
  alias bits is to_string [bit return string];
  subtype word_t is std_logic_vector;
  signal u : unsigned(7 downto 0) := x"5A";
  signal clk : logic := '0';
  signal foo : logic_vec(7 downto 0) := x"3C";
  signal word : word_t(3 downto 0) := "0110";
  signal b : bit := '1';
  signal n : integer;
  function flip(x : logic_vec) return logic_vec is
    variable r : logic_vec(x'range);
  begin
    for i in x'range loop
      r(i) := not x(i);
    end loop;
    return r;
  end function;
begin
  n <= to_int(fit(u, 4)) + to_int(u(7 downto 4));
  process
  begin
    wait for 1 ns;
    assert n = 15 severity failure;
    assert text(clk) & hex(foo) & bits(b) = "03C1" severity failure;
    assert flip(foo) = x"C3" and logic_vec'(foo(1 downto 0)) = "00" severity failure;
    assert logic_vec(word) = "0110" severity failure;
    clk <= '1';
    foo <= flip(foo);
    u <= x"F1";
    wait for 1 ns;
    assert text(clk) & "-" & hex(foo) = "1-C3" and n = 16 severity failure;
    std.env.finish;
    wait;
  end process;
end architecture;
