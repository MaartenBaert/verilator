// DESCRIPTION: Verilator: names in a bind to a VHDL entity that may mean two things
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilator lint_off VHDLCASE

module chk (
    input x
);
  wire inner = x;
endmodule

module t (
    input clk
);
  target u1 (.clk(clk));
  target #(.n(2)) u2 (.clk(clk));
  // The architecture has things with these names
  bind target chk check (.x(1'b0));
  bind target chk PLAIN (.x(1'b0));
  // Another instance could have this name
  bind target chk c1 (.x(Target.plain));
  bind target chk c2 (.x(target.plain));
  // These are fine
  bind target chk ext (.x(plain));
  bind target chk c3 (.x(ext.inner));
endmodule
