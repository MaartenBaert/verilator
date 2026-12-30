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
  type arr_t is array (0 to 1) of std_logic_vector(3 downto 0);
end;

library ieee;
use ieee.std_logic_1164.all;
use work.t_pkg.all;

entity t is
  port (a : in std_logic);
end;

architecture rtl of t is
  component with_generic is
    generic (n : natural := 1);
    port (a : in std_logic);
  end component;
  component with_integer is
    port (i : in natural);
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
  signal r : rec_t;
  signal m : arr_t;
begin
  u_generic : with_generic port map (a);
  u_integer : with_integer port map (i);
  u_record : with_record port map (r);
  u_array : with_array port map (m);
  u_range : without_range port map (m(0));
  u_elements : without_elements;
end;
