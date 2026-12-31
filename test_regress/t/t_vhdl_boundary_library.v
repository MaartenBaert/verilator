// DESCRIPTION: Verilator: bind to a module whose name two libraries have
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module target (
    input d
);
  wire Q;
endmodule

module t;
  reg d = 1'b1;
  target u (.d(d));
  bind target observer observer (.*);  // It has to be a bind to the module of this library

  initial begin
    #1 if (u.Q !== 1'b0) $stop;
    d = 1'b0;
    #1 if (u.Q !== 1'b1) $stop;
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
