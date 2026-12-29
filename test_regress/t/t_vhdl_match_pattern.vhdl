-- DESCRIPTION: Verilator: VHDL matching operators with patterns from tables
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

-- The '-' of a pattern counts wherever the constant that holds it is selected: an element, a
-- field, a slice, a part of a concatenation, an index known at run time, and a parameter of a
-- helper function, wherever that is called. The other operand is data, which may have the
-- record type of the table or a '-' as a don't-care.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity sub is
  generic (pat : std_logic_vector(3 downto 0));
  port (i : in std_logic_vector(3 downto 0); o : out boolean);
end entity;

architecture a of sub is
begin
  o <= std_match(i, pat);
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture a of t is
  subtype v4 is std_logic_vector(3 downto 0);
  type pats_t is array (0 to 2) of v4;
  constant pats : pats_t := ("1--0", "-01-", "0---");
  type insn_t is record
    pat : v4;
    op : integer range 0 to 15;
  end record;
  type insns_t is array (natural range <>) of insn_t;
  constant insns : insns_t(0 to 2) := (("0-1-", 1), (pat => "1--1", op => 2), ("----", 4));
  constant c : v4 := "1--0";
  constant unknown : v4 := "1XU0";
  type hits_t is array (0 to 2) of boolean;

  function reference(v, p : v4) return boolean is
  begin
    for i in v'range loop
      if p(i) /= '-' and p(i) /= v(i) then
        return false;
      end if;
    end loop;
    return true;
  end function;

  function helper(v, p : std_logic_vector) return boolean is
  begin
    return std_match(v, p);
  end function;

  function decode(v : v4) return integer is
  begin
    for i in insns'range loop
      if (v ?= insns(i).pat) = '1' then
        return insns(i).op;
      end if;
    end loop;
    return 0;
  end function;

  signal v, dont_care : v4 := "0000";
  signal decoded : insn_t;
  signal gen, sel : hits_t;
  signal when_else, with_select, if_generate, case_generate, same_type : boolean := false;
  signal insn : insn_t;
begin
  g : for i in pats'range generate
    u : entity work.sub generic map (pats(i)) port map (v, gen(i));
    sel(i) <= std_match(pats(i), v);
  end generate;

  when_else <= true when helper(v, "1--0") else false;
  with helper(v, "1--0") select with_select <= true when true, false when others;
  g_if : if helper("1010", "1--0") generate
    if_generate <= true;
  end generate;
  g_case : case helper("1010", pats(0)) generate
    when true => case_generate <= true;
    when others =>
  end generate;
  insn <= (v, 1) when v(0) = '1' else insns(1) when v = "0010" else (pat => v, op => 0);
  same_type <= std_match(insn.pat, insns(0).pat) when v /= "0010" else false;

  -- These are not matched, so what the '-' becomes does not matter
  dont_care <= "1--1" when v = "0101" else v;
  decoded <= (pat => "----", op => 3) when v = "0110" else (v, 2);

  process
    variable expected : integer;
  begin
    for n in 0 to 15 loop
      v <= std_logic_vector(to_unsigned(n, 4));
      wait for 1 ns;
      expected := 0;
      for i in insns'reverse_range loop
        if reference(v, insns(i).pat) then
          expected := insns(i).op;
        end if;
      end loop;
      assert decode(v) = expected severity failure;
      for i in pats'range loop
        assert std_match(v, pats(i)) = reference(v, pats(i)) severity failure;
        assert helper(v, pats(i)) = reference(v, pats(i)) severity failure;
        assert gen(i) = reference(v, pats(i)) severity failure;
        assert sel(i) = reference(v, pats(i)) severity failure;
        assert (unsigned(v) ?/= unsigned(pats(i))) = '0' or not reference(v, pats(i))
          severity failure;
        assert std_match(v(1 downto 0) & "11", pats(i)(1 downto 0) & "-1")
               = reference(v(1 downto 0) & "11", pats(i)(1 downto 0) & "-1") severity failure;
      end loop;
      assert std_match(v(1 downto 0), c(1 downto 0)) = (v(0) = '0') severity failure;
      assert std_match(v, "1-" & v(3 downto 2)) = reference(v, "1-" & v(3 downto 2))
        severity failure;
      assert std_match(v, insns(1).pat) = reference(v, "1--1") severity failure;
      assert when_else = reference(v, "1--0") severity failure;
      assert with_select = reference(v, "1--0") severity failure;
      assert if_generate and case_generate severity failure;
      assert same_type = (reference(v, "0-1-") and v /= "0010") severity failure;
      case? v is
        when pats(0) => assert reference(v, "1--0") severity failure;
        when others => assert not reference(v, "1--0") severity failure;
      end case?;
      -- Matches only a '-'
      case? v is
        when "1XX0" | "0UW1" => assert false severity failure;
        when others => null;
      end case?;
      assert not std_match(v, unknown) severity failure;
      assert std_match(c, unknown) severity failure;
    end loop;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
