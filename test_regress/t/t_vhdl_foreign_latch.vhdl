-- DESCRIPTION: Verilator: initial values of VHDL latches whose output may come back through Verilog
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity latches is
  generic (INIT : std_logic_vector(3 downto 0) := "1010");
  port (
    en, d : in std_logic_vector(3 downto 0);
    part, arr, rec, func : out std_logic_vector(3 downto 0);
    port_q : out std_logic_vector(3 downto 0) := "0110";
    back : out std_logic
  );
end;

architecture rtl of latches is
  component latch_path is
    port (a, d : in std_logic; r : out std_logic);
  end component;
  type arr_t is array (0 to 1) of std_logic_vector(1 downto 0);
  type rec_t is record
    a : std_logic;
    b : unsigned(2 downto 0);
  end record;
  function start(n : natural) return std_logic_vector is
    variable r : std_logic_vector(3 downto 0) := "0000";
  begin
    for i in 0 to n loop
      r := r(2 downto 0) & not r(3);
    end loop;
    return r;
  end;
  signal part_l : std_logic_vector(3 downto 0) := INIT;
  signal arr_l : arr_t := ("01", "10");
  signal rec_l : rec_t := (a => '1', b => "011");
  signal func_l : std_logic_vector(3 downto 0) := start(2);
  signal held : std_logic := '1';
  signal path : std_logic;
begin
  process (all)
  begin
    if en(0) = '1' then
      part_l(3 downto 2) <= d(3 downto 2);
    end if;
  end process;
  process (all)
  begin
    if en(1) = '1' then
      part_l(1 downto 0) <= d(1 downto 0);
    end if;
  end process;
  process (all)
  begin
    if en(0) = '1' then
      arr_l(to_integer(unsigned(d(0 downto 0)))) <= d(3 downto 2);
    end if;
    if en(1) = '1' then
      rec_l.b <= unsigned(d(2 downto 0));
    end if;
    if en(2) = '1' then
      func_l <= d;
      port_q <= d;
    end if;
  end process;
  part <= part_l;
  arr <= arr_l(1) & arr_l(0);
  rec <= rec_l.a & std_logic_vector(rec_l.b);
  func <= func_l;

  u_path : latch_path port map (held, d(0), path);
  process (all)
  begin
    if en(3) = '1' then
      held <= path;
    end if;
  end process;
  back <= held;
end;
