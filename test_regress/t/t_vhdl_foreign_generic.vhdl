-- DESCRIPTION: Verilator: generics of a component of VHDL as parameters of a Verilog module
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity stage is
  generic (n : positive);
  port (d : in unsigned(n - 1 downto 0); q : out unsigned(2 * n - 1 downto 0));
end;

architecture rtl of stage is
  constant step : natural := 3;
  -- In another order than the parameters, and with a default that needs a generic
  component scaler is
    generic (offset : integer := step; width : positive; invert : boolean := false);
    port (
      d : in unsigned(width - 1 downto 0);
      e : in unsigned(width - 1 downto 0) := to_unsigned(width, width);
      q : out unsigned(2 * width - 1 downto 0)
    );
  end component;
begin
  g : if n > 8 generate
    u : scaler generic map (width => n, invert => n mod 2 = 1, offset => -n) port map (d, d, q);
  else generate
    u : scaler generic map (width => n) port map (d => d, q => q);
  end generate;
end;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity t is
end;

architecture test of t is
  type sizes_t is array (0 to 4) of positive;
  constant sizes : sizes_t := (4, 8, 9, 16, 31);
  signal done : std_logic_vector(sizes'range) := (others => '0');
begin
  g : for i in sizes'range generate
    constant n : positive := sizes(i);
    signal d : unsigned(n - 1 downto 0) := (others => '0');
    signal q : unsigned(2 * n - 1 downto 0);
  begin
    u : entity work.stage generic map (n) port map (d, q);
    process
      variable want : unsigned(n - 1 downto 0);
    begin
      for k in 0 to 9 loop
        d <= to_unsigned((k * 5) mod 16, n);
        wait for 1 ns;
        if n > 8 then
          want := d + d - n;
          if n mod 2 = 1 then
            want := not want;
          end if;
        else
          want := d + n + 3;
        end if;
        assert q(n - 1 downto 0) = want severity failure;
        assert (and q(2 * n - 1 downto n)) = '1' severity failure;
      end loop;
      done(i) <= '1';
      wait;
    end process;
  end generate;
  process
  begin
    wait for 20 ns;
    assert (and done) = '1' severity failure;
    report "All checks passed";
    std.env.finish;
  end process;
end;
