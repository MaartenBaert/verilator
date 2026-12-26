-- DESCRIPTION: Verilator: VHDL names declared twice in a region
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- Only overloadable names may be declared twice (IEEE 1076-2008 12.3)

entity t is
end entity;

architecture a of t is
  type enum_t is (red, green, red);
  type rec_t is record
    f : integer;
    f : integer;
  end record;
  signal s_comp, s_func, s_label, s_alias : integer;
  component s_comp is
  end component;
  function s_func return integer is
  begin
    return 1;
  end function;
  subtype green is integer;
  alias s_alias is s_func;
  component ports is
    port (
      p : in integer;
      p : in integer
    );
  end component;
  -- Legal: overloaded literals and subprograms
  type enum2_t is (blue, green);
  function green return integer is
  begin
    return 1;
  end function;
begin
  s_label : process
    -- Legal: another region
    variable s_comp : integer;
  begin
    wait;
  end process;
  g_false : if false generate
    signal x : integer;
    constant x : integer := 1;
  begin
  end generate;
end architecture;
