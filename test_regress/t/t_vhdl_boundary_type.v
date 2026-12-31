// DESCRIPTION: Verilator: types of VHDL that Verilog can use
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module watch (
    input int negative,
    input ok,
    input real half,
    input bit first
);
  initial begin
    #1;
    if (negative !== -3 || !ok || half != 0.5 || first !== 0) $stop;
  end
endmodule

module t;
  int count = -8;
  logic flag = 0;
  real level = 1.25;
  int less;
  wire unflag;
  real twice;
  int less2;
  kinds u (.*);
  kinds #(
      .n(5)
  ) u2 (
      .count(4),
      .flag(1'b1),
      .level(-1.0),
      .less(less2),
      .unflag(),
      .twice()
  );
  bind kinds watch w (.first(up[0]), .*);
  initial begin
    #1;
    if (less !== -9 || !unflag || twice != 2.5 || less2 !== 3) $stop;
    if (u.tiny !== 200 || $bits(u.tiny) != 32 || u.negative >= 0 || u.negative !== -3) $stop;
    if (u.ok !== 1 || $bits(u.ok) != 1 || u.half != 0.5) $stop;
    if (u.up[0] !== 0 || u.up[3] !== 1 || u.off[7] !== 1 || u.off >= 0) $stop;
    if (u.total !== 3 || u2.total !== 5) $stop;
    #1;
    u.tiny = 17;
    u2.negative = -8;
    u.off[4] = 0;
    #1;
    if (u.tiny !== 17 || u2.tiny !== 200 || u2.negative !== -8 || u.off !== -8) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
