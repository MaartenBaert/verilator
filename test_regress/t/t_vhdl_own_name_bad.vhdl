-- DESCRIPTION: Verilator: a name used within its own declaration
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package names is
  constant a : integer := 3;
end package names;

use work.names.all;

entity t is
  generic (a, b : integer := a);
  port (q : out integer);
end entity t;

architecture rtl of t is
begin
  q <= b;
end architecture rtl;

use work.names.all;

entity sub is
  port (a, b : in integer := a);
end entity sub;

use work.names.all;

architecture rtl of sub is
  function f (a, b : integer := a) return integer is
  begin
    return b;
  end function f;
begin
end architecture rtl;

use work.names.all;

architecture signals of sub is
  component child is
    generic (a, b : integer := a);
  end component child;
begin
  p : process
    variable a, b : integer := a;
  begin
    wait;
  end process p;
end architecture signals;

use work.names.all;

package objects is
  constant a, b : integer := a;
end package objects;
