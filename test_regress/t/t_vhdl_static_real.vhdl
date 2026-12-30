-- DESCRIPTION: Verilator: VHDL static values with integers in a real, and static reals
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package scaling is
  generic (factor : real);
  function get return real;
end;

package body scaling is
  function get return real is
  begin
    return factor;
  end;
end;

package numbers is
  type reals is array (natural range <>) of real;
  type item is record
    weight : real;
    count : integer;
  end record;
  constant LIST : reals(0 to 2) := (3.0, 7.0, 0.5);
  constant THING : item := (weight => 2.5, count => 4);
  function pick(values : reals; index : integer) return real;
end;

package body numbers is
  function pick(values : reals; index : integer) return real is
  begin
    return values(index);
  end;
end;

use work.numbers.all;

entity leaf is
  generic (
    factor : real;
    second : real := LIST(0) + 1.0;
    bits : bit_vector(integer(second) downto 0) := "10000"
  );
  port (factor_out, second_out : out real);
end;

architecture test of leaf is
begin
  factor_out <= factor;
  second_out <= second;
end;

use work.numbers.all;

entity t is
end;

architecture test of t is
  package tripled is new work.scaling generic map (LIST(0));
  package called is new work.scaling generic map (pick(LIST, 1));
  constant LONG : time := 10000000000000001 fs;
  -- Each operator of integers in a real has its exact result
  constant MODULO : real := real((LONG / 1 fs) mod 2);
  constant REMAINDER : real := real(time'pos(LONG) rem 2);
  constant QUOTIENT : real := real((LONG / 1 fs) / 10000000 / 1000000 * 3);
  constant DIFFERENCE : real := real(time'pos(LONG) - time'pos(10000000000000000 fs));
  constant HALF : real := real(7 / 2);
  constant NEGATIVE : real := real((-7) mod 4) + real((-7) rem 4) + real(-7 / 2);
  constant LESS : boolean := time'pos(10000000000000000 fs) < time'pos(LONG);
  constant EQUAL : boolean := time'pos(10000000000000000 fs) = time'pos(LONG);
  constant LOWEST : integer := -2147483648;
  constant ONES : integer := (-1) ** 101 + 1 ** 100 + 0 ** 3;
  constant CEILING : integer := integer(LIST(1) * LIST(2));
  subtype level is real range LIST(2) to LIST(1);
  constant SPAN : real := level'high - level'low;
  type matrix is array (0 to 0) of reals(0 to 1);
  constant TABLE : matrix := (0 => (1.25, 2.25));
  signal factors, seconds : reals(0 to 3);
begin
  indexed : entity work.leaf generic map (LIST(1)) port map (factors(0), seconds(0));
  selected : entity work.leaf generic map (THING.weight, TABLE(0)(1) * 2.0, "111111")
    port map (factors(1), seconds(1));
  result : entity work.leaf generic map (pick(LIST, 2) + real(THING.count))
    port map (factors(2), seconds(2));
  exact : entity work.leaf generic map (real((LONG / 1 fs) mod 2)) port map (factors(3), seconds(3));

  process
  begin
    wait for 1 ns;
    assert MODULO = 1.0 and REMAINDER = 1.0 and DIFFERENCE = 1.0 severity failure;
    assert QUOTIENT = 3000.0 and HALF = 3.0 and NEGATIVE = -5.0 severity failure;
    assert LESS and not EQUAL severity failure;
    assert LOWEST + 2147483647 = -1 and ONES = 0 and CEILING = 4 severity failure;
    assert SPAN = 6.5 severity failure;
    assert tripled.get = 3.0 and called.get = 7.0 severity failure;
    assert factors(0) = 7.0 and seconds(0) = 4.0 severity failure;
    assert factors(1) = 2.5 and seconds(1) = 4.5 severity failure;
    assert factors(2) = 4.5 and factors(3) = 1.0 severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end;
