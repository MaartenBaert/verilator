-- DESCRIPTION: Verilator: no combinational loop through a record or an array of VHDL
--
-- This program is free software; you can redistribute it and/or modify it
-- under the terms of either the GNU Lesser General Public License Version 3
-- or the Perl Artistic License Version 2.0.
-- SPDX-FileCopyrightText: 2027 Wilson Snyder
-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
package t_types is
  type nibbles is array (natural range <>) of unsigned(3 downto 0);
  type bus_t is record
    req : std_logic; data : unsigned(3 downto 0); ack : std_logic; sum : unsigned(3 downto 0);
  end record;
  type buses is array (0 to 1) of bus_t;
end;

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.t_types.all;
entity responder is port (i : in bus_t; ack : out std_logic; sum : out unsigned(3 downto 0)); end;
architecture a of responder is begin
  ack <= i.req;
  sum <= i.data + 1;
end;

library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all; use work.t_types.all;
entity t is
  port (x : in unsigned(3 downto 0); y : out nibbles(0 to 3));
end;
architecture a of t is
  signal stage : nibbles(0 to 5);  -- Each element depends on the one before it
  signal b, c  : bus_t;  -- A request and its answer in one record
  signal n     : buses;  -- The same in an array
begin
  stage(0) <= x;
  g : for i in 1 to 5 generate stage(i) <= rotate_left(stage(i - 1), 1) xor to_unsigned(i, 4); end generate;
  y(0) <= stage(5);

  b.req <= x(0);
  b.data <= not x;
  u_b : entity work.responder port map (i => b, ack => b.ack, sum => b.sum);
  c <= b;
  y(1) <= c.sum when c.ack = '1' else c.data;

  n(0).req <= x(1);
  n(0).data <= x;
  u_n : entity work.responder port map (i => n(0), ack => n(0).ack, sum => n(0).sum);
  n(1).req <= n(0).ack;
  n(1).data <= n(0).sum;
  u_m : entity work.responder port map (i => n(1), ack => n(1).ack, sum => n(1).sum);
  y(2) <= n(1).sum;
  y(3) <= "000" & n(1).ack;
end;
