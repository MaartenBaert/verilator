// DESCRIPTION: Verilator: names that a scope has twice in different cases, or not at all
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package pkg;
  localparam D = 1'b1;
endpackage

package other_pkg;
  localparam d = 1'b1;
endpackage

module watch (
    input d
);
endmodule

module unused;
  wire D, d;
  leaf not_reported (.*);
endmodule

module local_names (
    input D,
    input d
);
  leaf bad (.*);
endmodule

module import_and_local;
  import pkg::D;
  wire d;
  leaf bad (.*);
endmodule

module two_packages;
  import pkg::*;
  import other_pkg::*;
  leaf bad (.*);
endmodule

module enclosing;
  wire D, d;
  if (1) begin : first
    leaf bad (.*);
  end
  if (1) begin : second
    wire D;
    leaf good (.*);  // The innermost scope that has the name decides
  end
endmodule

module import_and_package;
  import pkg::*;
  wire d;
  leaf good (.*);  // A declaration comes before a wildcard import, as within Verilog
endmodule

module extended;
  wire D;
  exact bad (.*);  // It has \d\, which only d fits
endmodule

module t;
  local_names u1 (.D(1'b0), .d(1'b0));
  import_and_local u2 ();
  two_packages u3 ();
  enclosing u4 ();
  import_and_package u5 ();
  extended u6 ();
  target u7 (.q());
  bind target leaf entity_star (.*);
  bind target watch module_star (.*);
  bind target watch module_named (.d(d));
  bind target watch good (.d(D));
endmodule
