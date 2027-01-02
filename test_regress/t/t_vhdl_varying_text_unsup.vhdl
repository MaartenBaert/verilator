-- DESCRIPTION: Verilator: uses of VHDL strings that need a length at elaboration
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

entity sub is
  port (
    fixed : in string(1 to 11) := (others => ' ');
    open_range : in string := "abc"
  );
end entity;

architecture rtl of sub is
begin
end architecture;

entity t is
  port (
    n : in integer;
    c : in character
  );
end entity;

architecture rtl of t is
  type pair_t is array (0 to 1) of string(1 to 3);
  signal pair : pair_t;
  signal three : string(1 to 3);
  signal other : string(1 to 3);
  signal longest : string(1 to 11);
  signal empty : string(1 to 0);

  function word(v : integer) return string is
    constant WORDS : string := "onethree";
  begin
    if v < 0 then
      return WORDS(1 to 3);
    end if;
    return WORDS(4 to 8);
  end function;

  function head(s : string(1 to 2)) return string is
  begin
    return s;
  end function;

  procedure copy(s : string) is
    variable v : string(1 to s'length) := s;
  begin
    report v;
  end procedure;

  procedure copy_range(s : string) is
    variable v : string(s'range) := s;
  begin
    report v;
  end procedure;

  procedure each(s : string) is
  begin
    for i in s'range loop
      report s(i to i);
    end loop;
  end procedure;

  procedure pad(s : string) is
  begin
    report s & (1 to 20 - s'length => ' ');
  end procedure;

  procedure tail(s : string) is
  begin
    report s(2 to s'length);
  end procedure;

  procedure bounds(s : string) is
  begin
    report integer'image(s'left);
  end procedure;

  procedure constants(s : string) is
    constant C : string(1 to 4) := s;
    constant P : string(1 to 4) := ('a', s);
  begin
    report C & P;
  end procedure;
begin
  three <= integer'image(n);
  longest <= integer'image(n);
  empty <= integer'image(n);

  -- With room for the longest text
  whole : entity work.sub port map (fixed => integer'image(n));
  part : entity work.sub port map (fixed(1 to 11) => integer'image(n));
  unconstrained : entity work.sub port map (open_range => integer'image(n));

  process (n, c)
    subtype two_t is string(1 to 2);
    variable none : string(1 to 0);
  begin
    none := integer'image(n);
    longest(3 to 2) <= integer'image(n);
    other <= character'image(c);
    pair <= (word(n), "abc");
    report head(integer'image(n));
    report two_t'(integer'image(n));
    copy(integer'image(n));
    copy_range(integer'image(n));
    each(integer'image(n));
    pad(integer'image(n));
    tail(integer'image(n));
    bounds(word(n));
    report "" & word(n)(4);
    constants(integer'image(n));
  end process;
end architecture;
