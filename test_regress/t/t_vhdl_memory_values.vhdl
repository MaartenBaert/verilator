-- DESCRIPTION: Verilator: every kind of initial value of a large memory
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.table_pkg.all;  -- Written by the script of the test: word_t, mem_t, SIZE and TABLE

entity t is end entity;

architecture a of t is
  type rec_t is record
    mem : mem_t;
    last : integer;
  end record;
  type banks_t is array (0 to 1) of mem_t;
  type bits_t is array (0 to 2 * SIZE - 1) of std_logic_vector(2 downto 0);

  function word(i : integer) return word_t is
  begin
    return word_t(to_unsigned(i, 32) xor x"00a50000");
  end function;

  procedure put(mem : inout mem_t; i : in integer; v : in word_t) is
  begin
    mem(i) := v;
  end procedure;

  function get(mem : mem_t; i : integer) return word_t is
  begin
    return mem(i);
  end function;

  function plain return mem_t is
    variable r : mem_t;
  begin
    for i in r'range loop
      r(i) := word(i);
    end loop;
    return r;
  end function;

  function by_procedure return mem_t is
    variable r : mem_t;
  begin
    for i in r'range loop
      put(r, i, word(i));
    end loop;
    return r;
  end function;

  -- A call that takes all of the memory copies it, so only some do
  function by_call return mem_t is
    variable r : mem_t := plain;
  begin
    for i in 1 to 100 loop
      r(i) := word_t(unsigned(get(r, i - 1)) + 3);
    end loop;
    return r;
  end function;

  function parts return rec_t is
    variable r : rec_t;
    variable b : banks_t;
  begin
    for i in mem_t'range loop
      r.mem(i)(15 downto 0) := word(i)(15 downto 0);
      r.mem(i)(31 downto 16) := x"1234";
      r.last := i;
      b(i mod 2)(i) := r.mem(i);
    end loop;
    r.mem(0 to 3) := (word(5), word(6), b(1)(1), b(0)(1));
    return r;
  end function;

  signal zeros : mem_t := (others => (others => '0'));
  signal ones : mem_t := (others => (others => '1'));
  signal same : mem_t := (others => x"deadbeef");
  signal odd : bits_t := (others => "110");
  signal some : mem_t := (2 => x"00000007", others => (others => '0'));
  signal filled : mem_t := plain;
  signal put_in : mem_t := by_procedure;
  signal called : mem_t := by_call;
  signal rec : rec_t := parts;
  signal from_table : mem_t := TABLE;
  constant ROM : mem_t := TABLE;
  constant COMPUTED : mem_t := plain;
begin
  process
    variable want : word_t;
    variable i : integer := 0;
  begin
    -- One that nothing writes is a constant in the places that read it
    zeros(SIZE - 1) <= x"00000001";
    ones(SIZE - 1) <= x"ffffffff";
    same(SIZE - 1) <= x"deadbeef";
    odd(0) <= "110";
    some(SIZE - 1) <= x"00000000";
    wait for 1 ns;
    while i < SIZE loop
      if i = SIZE - 1 then
        assert zeros(i) = x"00000001" severity failure;
      else
        assert zeros(i) = x"00000000" severity failure;
      end if;
      assert ones(i) = x"ffffffff" and same(i) = x"deadbeef" severity failure;
      assert odd(i) = "110" and odd(i + SIZE) = "110" severity failure;
      if i = 2 then
        assert some(i) = x"00000007" severity failure;
      else
        assert some(i) = x"00000000" severity failure;
      end if;
      assert filled(i) = word(i) and put_in(i) = word(i) and COMPUTED(i) = word(i) severity failure;
      if i <= 100 then
        assert called(i) = word_t(unsigned(word(0)) + 3 * i) severity failure;
      else
        assert called(i) = word(i) severity failure;
      end if;
      want := x"1234" & word(i)(15 downto 0);
      if i = 0 or i = 1 then
        want := word(5 + i);
      elsif i = 2 then
        want := x"12340001";
      elsif i = 3 then
        want := x"00000000";
      end if;
      assert rec.mem(i) = want severity failure;
      want := word_t(to_unsigned((i mod 4096) * 40503, 32) xor (to_unsigned(i, 16) & x"0000"));
      assert from_table(i) = want and ROM(i) = want severity failure;
      i := i + 1;
    end loop;
    assert rec.last = SIZE - 1 severity failure;
    assert ROM(77) = word_t(to_unsigned(77 * 40503, 32) xor x"004d0000") severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
  end process;
end architecture;
