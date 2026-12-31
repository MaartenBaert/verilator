-- DESCRIPTION: Verilator: PSL outside a unit, in one that is needed, and in one that is not
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

vunit before (t) {
  assume always a = '1';
}

default clock is rising_edge(clk);

entity unused is
  port (clk : in bit);
end entity unused;

architecture rtl of unused is
  default clock is rising_edge(clk);
begin
  assert always clk = '1';
end architecture rtl;

use work.helpers.all;

entity t is
  port (clk, a, b : in bit; q : out bit);
end entity t;

architecture rtl of t is
  function rose (x : bit) return boolean is
  begin
    return x = '1';
  end function rose;
begin
  q <= a;
  assert rose(a) report "VHDL";
  assert a'stable report "VHDL";
  assert true and work.helpers.nexttime(0) report "VHDL";
  assert fell(a);
  assert (prev(a) = '1') or b = '1';
  assert (a = '1') before (b = '1');
  assert always(a = '1');  -- Maybe the function of the package
end architecture rtl;

package helpers is
  function always (x : boolean) return boolean;
  function nexttime (n : integer) return boolean;
end package helpers;

package body helpers is
  function always (x : boolean) return boolean is
  begin
    return x;
  end function always;
  function nexttime (n : integer) return boolean is
  begin
    return n /= 0;
  end function nexttime;
end package body helpers;

vunit after (t) {
  assume always a = '1';
}
