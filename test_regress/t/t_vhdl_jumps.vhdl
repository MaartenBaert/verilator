-- DESCRIPTION: Verilator: exit, next, a failing assertion and a final wait leave the rest of the run
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- Loops that are left early, against the same with flags. Branches are nested up to a depth of 16,
-- and jump out of the loop beyond it.
entity loops is
  generic (n : positive);
  port (clk : in std_logic; x : in unsigned(31 downto 0));
end entity;

architecture a of loops is
  subtype u8 is unsigned(7 downto 0);
  signal comb : u8;
begin
  -- No latch, as every path assigns it
  process (all)
    variable r : u8;
  begin
    r := x(7 downto 0);
    for i in 0 to n - 1 loop
      exit when x(i mod 32) = '1';
      r := r + i;
    end loop;
    comb <= r;
  end process;

  process (clk)
    variable r, s, rr, ss : u8;
    variable left, skip, stop : boolean;
    variable c, cc : natural;
  begin
    if rising_edge(clk) then
      -- exit and next at several places of the body
      r := x(7 downto 0);
      s := x"05";
      rr := r;
      ss := s;
      for i in 0 to n - 1 loop
        next when x(i mod 32) = '1';
        r := r + i;
        case x((i + 7) mod 32) is
          when '1' =>
            s := s + 1;
            exit;
          when others =>
            if x((i + 3) mod 32) = '1' then
              s := s xor r;
              next;
            end if;
            r := r + 3;
        end case;
        s := s + r;
      end loop;
      left := false;
      for i in 0 to n - 1 loop
        if not left and x(i mod 32) = '0' then
          rr := rr + i;
          if x((i + 7) mod 32) = '1' then
            ss := ss + 1;
            left := true;
          elsif x((i + 3) mod 32) = '1' then
            ss := ss xor rr;
          else
            rr := rr + 3;
            ss := ss + rr;
          end if;
        end if;
      end loop;
      assert r = rr and s = ss report "for" severity failure;

      -- The labels of the outer loop in the inner one
      outer : for j in 0 to 2 loop
        for i in 0 to n - 1 loop
          exit outer when x((i + j * 11) mod 32) = '1' and x((i + 4) mod 32) = '1';
          next outer when x((i + j) mod 32) = '0';
          r := r + i;
        end loop;
        s := s + r;
      end loop;
      stop := false;
      for j in 0 to 2 loop
        skip := false;
        for i in 0 to n - 1 loop
          if not stop and not skip then
            if x((i + j * 11) mod 32) = '1' and x((i + 4) mod 32) = '1' then
              stop := true;
            elsif x((i + j) mod 32) = '0' then
              skip := true;
            else
              rr := rr + i;
            end if;
          end if;
        end loop;
        if not stop and not skip then
          ss := ss + rr;
        end if;
      end loop;
      assert r = rr and s = ss report "nested" severity failure;

      -- A number of iterations that is not known
      c := 0;
      while c < n loop
        c := c + 1;
        next when x(c mod 32) = '1';
        r := r + c;
        exit when x((c + 7) mod 32) = '1';
      end loop;
      cc := 0;
      left := false;
      while cc < n and not left loop
        cc := cc + 1;
        if x(cc mod 32) = '0' then
          rr := rr + cc;
          left := x((cc + 7) mod 32) = '1';
        end if;
      end loop;
      assert r = rr and c = cc report "while" severity failure;

      rr := x(7 downto 0);
      left := false;
      for i in 0 to n - 1 loop
        left := left or x(i mod 32) = '1';
        if not left then
          rr := rr + i;
        end if;
      end loop;
      assert comb = rr report "comb" severity failure;
    end if;
  end process;
end architecture;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end entity;

architecture a of t is
  signal clk : std_logic := '0';
  signal x : unsigned(31 downto 0) := x"00000001";
  signal count : natural := 0;
  signal stopped, after_stop : boolean := false;
begin
  few : entity work.loops generic map (n => 3) port map (clk => clk, x => x);
  below : entity work.loops generic map (n => 15) port map (clk => clk, x => x);
  limit : entity work.loops generic map (n => 16) port map (clk => clk, x => x);
  above : entity work.loops generic map (n => 17) port map (clk => clk, x => x);
  many : entity work.loops generic map (n => 40) port map (clk => clk, x => x);

  -- A wait without end in a branch: nothing after the branch runs
  process
  begin
    wait until rising_edge(clk);
    count <= count + 1;
    if count = 5 then
      stopped <= true;
      wait;
    end if;
    after_stop <= stopped;
  end process;

  process
    variable v : unsigned(31 downto 0) := x"2545f491";
  begin
    for i in 1 to 500 loop
      v := v xor shift_left(v, 13);
      v := v xor shift_right(v, 17);
      v := v xor shift_left(v, 5);
      -- Also with few ones, as they end the loops
      x <= v when i mod 3 = 0 else v and shift_left(v, 9) and shift_right(v, 7);
      wait for 1 ns;
      clk <= '1';
      wait for 1 ns;
      clk <= '0';
      wait for 1 ns;
    end loop;
    assert stopped and not after_stop and count = 6 report "wait" severity failure;
    report "*-* All Finished *-*";
    std.env.finish;
    wait;
  end process;
end architecture;
