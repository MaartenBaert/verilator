-- DESCRIPTION: Verilator: a configuration named as the top module
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3,
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2026 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package consts is
  constant five : integer := 5;
end package;

entity leaf is
  generic (g : integer := 1);
  port (o : out integer);
end entity;

architecture plus of leaf is
begin
  o <= g + 100;
end architecture;

architecture times of leaf is
begin
  o <= g * 100;
end architecture;

entity mid is
  port (o : out integer);
end entity;

architecture a of mid is
  component part is
    port (o : out integer);
  end component;
begin
  u : part port map (o);
end architecture;

configuration mid_times of mid is
  for a
    for u : part
      use entity work.leaf(times);
    end for;
  end for;
end configuration;

-- The same entity twice: the recursion ends in the configured architecture
entity dut is
  generic (deep : boolean := true);
  port (o : out integer);
end entity;

architecture leafy of dut is
begin
  o <= 7;
end architecture;

architecture wrap of dut is
  component dut is
    generic (deep : boolean);
    port (o : out integer);
  end component;
  component virtual is
    port (o : out integer);
  end component;
  component part is
    port (o : out integer);
  end component;
  signal inner, used, mapped : integer;
begin
  u0 : dut generic map (deep => false) port map (inner);
  u1 : virtual port map (used);
  u2 : part port map (mapped);
  o <= inner;

  process begin
    wait for 1 ns;
    assert inner = 7 severity failure;
    assert used = 100 severity failure;
    assert mapped = 105 severity failure;
    report "checked";
    wait;
  end process;
end architecture;

-- Not the top one, so it does not apply
configuration other_cfg of dut is
  for wrap
    for u2 : part
      use entity work.leaf(times);
    end for;
  end for;
end configuration;

use work.consts.all;

configuration cfg_top of dut is
  for wrap
    for u0 : dut
      use entity work.dut(leafy);
    end for;
    for u1 : virtual
      use configuration work.mid_times;
    end for;
    for u2 : part
      use entity work.leaf(plus) generic map (g => five);
    end for;
  end for;
end configuration;
