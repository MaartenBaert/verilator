-- DESCRIPTION: Verilator: VHDL type or alias of a subprogram after a constant on the same line
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee; use ieee.std_logic_1164.all;
entity t_vhdl_decl_same_line is end;
architecture a of t_vhdl_decl_same_line is
  function last(v : std_logic_vector) return integer is constant c : integer := v'length; subtype t is integer range 1 to c; begin return t'high; end;
  function ends(v : std_logic_vector) return std_logic_vector is
    constant c : integer := v'length; subtype t is std_logic_vector(c - 1 downto 0); variable x : t := v; alias y : std_logic_vector(1 to c) is x; variable r : std_logic_vector(1 downto 0);
  begin r := y(1) & y(c); return r; end;
  signal s : std_logic_vector(4 downto 0) := "10110"; signal n : integer := 3; alias q : std_logic_vector(0 to 4) is s;
begin
  process
    procedure p is constant c : integer := n; type t is array (c to c + 2) of integer; variable x : t := (others => c); begin wait for 2 ns; assert x'low = 3 and x(5) = 3 report "array" severity failure; end;
    procedure w is variable k : integer := n; subtype t is integer range k to k + 1; begin assert t'low = 7 report "subtype" severity failure; end;
  begin
    wait for 1 ns; assert n = 3; assert last(s) = 5 report "constant" severity failure; assert ends(s) = "10" and ends("01") = "01" report "alias" severity failure; assert q(0 to 1) = "10" report "signal" severity failure;
    n <= 7 after 1 ns; p; w; report "*-* All Finished *-*"; wait;
  end process;
end;
