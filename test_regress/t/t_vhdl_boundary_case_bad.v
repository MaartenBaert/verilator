// DESCRIPTION: Verilator: names that may mean several things across the boundary of Verilog and VHDL
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module Both (
    input a
);
endmodule

module same (
    input a
);
endmodule

module only (
    input a
);
endmodule

module Only (
    input a
);
endmodule

module unused;
  Both not_reported (.a(1'b0));
endmodule

module t (
    input A,
    input a
);
  Both b0 (.a(a));  // The module by its exact name
  both b1 (.a(a));  // The entity by its exact name
  same b2 (.a(a));
  Ext b3 (.a(a));  // Entity ext or \Ext\
  Ext_only good0 (.a(a));
  two_ports b4 (.Q(a));
  two_ports good1 (.q(a));
  two_ports b5 (.*);
  Only good2 (.a(a));  // Within Verilog, the case decides
  only good3 (.a(a));
  parent good4 (.a(a));
endmodule
