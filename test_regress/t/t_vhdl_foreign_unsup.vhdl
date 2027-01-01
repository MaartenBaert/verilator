-- DESCRIPTION: Verilator: what an instance of a Verilog module in VHDL does not support
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;

package t_pkg is
  type rec_t is record
    f : std_logic;
  end record;
  type color_t is (red, green);
  type arr_t is array (0 to 1) of std_logic_vector(3 downto 0);
end;

library ieee;
use ieee.std_logic_1164.all;
use work.t_pkg.all;

entity t is
  port (a : in std_logic);
end;

architecture rtl of t is
  component with_record_generic is
    generic (r : rec_t := (f => '1'));
    port (a : in std_logic);
  end component;
  component with_metavalue is
    generic (v : std_logic_vector(1 downto 0));
    port (a : in std_logic);
  end component;
  component with_enumeration is
    generic (c : color_t := red);
    port (a : in std_logic);
  end component;
  component with_time is
    generic (d : time := 1 ns);
    port (a : in std_logic);
  end component;
  component with_character is
    generic (c : character := 'a');
    port (a : in std_logic);
  end component;
  component with_natural is
    generic (n : natural);
    port (a : in std_logic);
  end component;
  component with_enumeration_port is
    port (c : in color_t);
  end component;
  component with_time_port is
    port (d : in time);
  end component;
  component with_inout_real is
    port (x : inout real);
  end component;
  component with_record is
    port (r : in rec_t);
  end component;
  component with_array is
    port (r : in arr_t);
  end component;
  component without_range is
    port (v : in std_logic_vector);
  end component;
  component without_elements is
    port (v : in std_logic_vector(0 downto 1) := "");
  end component;
  signal i : natural;
  signal c : color_t;
  signal d : time;
  signal x : real;
  signal r : rec_t;
  signal m : arr_t;
begin
  u_signal : with_natural generic map (i) port map (a);
  u_record_generic : with_record_generic port map (a);
  u_enumeration : with_enumeration port map (a);
  u_time : with_time port map (a);
  u_character : with_character port map (a);
  u_unknown : with_metavalue generic map ("0X") port map (a);
  u_high_z : with_metavalue generic map ("Z0") port map (a);
  u_dont_care : with_metavalue generic map ("1-") port map (a);
  u_weak : with_metavalue generic map ("W1") port map (a);
  u_initial : with_metavalue generic map ((others => 'U')) port map (a);
  u_enumeration_port : with_enumeration_port port map (c);
  u_time_port : with_time_port port map (d);
  u_inout_real : with_inout_real port map (x);
  u_record : with_record port map (r);
  u_array : with_array port map (m);
  u_range : without_range port map (m(0));
  u_elements : without_elements;
end;
