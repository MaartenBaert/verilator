-- DESCRIPTION: Verilator: VHDL constants of types with unconstrained elements
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The value of a constant gives the index ranges of its elements. Also parts of an inout port

library ieee; use ieee.std_logic_1164.all;
package p is
  type t_rec is record a : std_logic_vector; b : string; end record;
  type t_arr is array (natural range <>) of t_rec;
  constant c : t_arr := ((a => "00", b => "ab"), (a => "01", b => "cd"));
end package;
library ieee; use ieee.std_logic_1164.all; use work.p.all;
entity bus4 is port (p : inout std_logic_vector(3 downto 0); en : in std_logic;
d : in std_logic_vector(3 downto 0); q : out std_logic_vector(3 downto 0)); end entity;
architecture a of bus4 is begin p <= d when en = '1' else "ZZZZ"; q <= to_x01(p); end architecture;
library ieee; use ieee.std_logic_1164.all; use work.p.all;
entity t is end entity;
architecture a of t is
  type string_array is array (natural range <>) of string;
  type rec is record data : std_logic_vector; dummy : integer; end record;
  type rec_array is array (natural range <>) of rec;
  constant strs : string_array(0 to 1) := ("TEST 0", "TEST 1");
  constant recs : rec_array := (("0001", 7), ("0100", 1));
  type ua is array (natural range <>) of bit_vector;
  type ia is array (natural range <>) of integer_vector;
  signal iv : ia(0 to 1)(1 to 2) := ((1, 2), (3, 4));
  type fx is array (0 to 2) of std_logic_vector;
  constant fe : fx := ("01", "10", "11");
  function mk (n : natural) return ua is begin return ua'(0 => "01"); end function mk;
  signal hi : std_logic_vector(1 downto 0); signal l0, l1 : std_logic;
  signal en, en2 : std_logic := '0'; signal d, q : std_logic_vector(3 downto 0) := "0000";
begin
  b : entity work.bus4 port map (p(3 downto 2) => hi, p(1) => l1, p(0) => l0, en => en, d => d,
    q => q);
  hi <= "10" when en2 = '1' else "ZZ"; l0 <= '1' when en2 = '1' else 'Z';
  l1 <= '1' when en2 = '1' else 'Z';
  process begin
    wait for 1 ns;
    assert mk(0)(0)(1) = '1' and mk(0)(0)(0) = '0' severity failure;
    assert c'length = 2 and c(1).a = "01" and c(1).b = "cd" and c(0).b(1) = 'a'
      and strs(1) = "TEST 1" and strs(0)(6) = '0' severity failure;
    assert recs(0).data(3) = '1' and recs(1).data = "0100" and recs(0).dummy = 7 severity failure;
    assert fe(1) = "10" and fe(0)(0) = '0' severity failure;
    assert iv(1)(1) = 3 and iv(0) = (1, 2) severity failure;
    d <= "0110"; en <= '1'; wait for 1 ns;
    assert hi = "01" and l1 = '1' and l0 = '0' and q = "0110" severity failure;
    en <= '0'; en2 <= '1'; wait for 1 ns;
    assert q = "1011" and hi = "10" severity failure;
    wait;
  end process;
end architecture;
