-- DESCRIPTION: Verilator: directives, declarations and assertions of PSL
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity t is
  port (
    clk, a, b : in bit;
    q : out bit
  );
end entity t;

architecture rtl of t is
  default clock is clk'event and clk = '1';
begin
  q <= a;
  property p0 is always a -> next b;
  sequence s0 is {a ; b};
  assert always (a = '1' -> next (b = '1'));
  assert always a = '1' -> b = '1' report "x" severity error;
  assert never (a = '1' and b = '1');
  assert never {a ; b} report "y";
  l1 : assert (always p0);
  assert p0;
  assert a = '1' -> next[3] (b = '1');
  assert (a = '1' until b = '1') @(clk'event);
  assume always a = '0';
  l2 : assume never b = '1';
  assume_guarantee always a = '0';
  restrict {a ; b[*]};
  restrict_guarantee {a};
  l3 : cover {a ; b} report "z";
  cover s0;
  fairness b;
  strong fairness a, b;
end architecture rtl;
