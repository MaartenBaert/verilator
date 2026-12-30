// DESCRIPTION: Verilator: VHDL ports that a Verilog module drives
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

// The defaults of the ports are no drivers beside those of this module
module t;
  reg oe = 1'b1;
  reg d = 1'b0;
  wire io;
  wire wired;
  wire [3:0] part;
  wire [2:0] q;

  assign io = oe ? d : 1'bz;
  assign wired = d;
  assign part = oe ? {4{d}} : 4'bz;

  monitor u_monitor (.io(io), .wired(wired), .part(part), .q(q));

  initial begin
    #1;
    if (q !== 3'b000 || part !== 4'h0) $stop;
    d = 1'b1;
    #1;
    if (q !== 3'b111 || part !== 4'hf) $stop;
    d = 1'b0;
    #1;
    if (q !== 3'b000 || part !== 4'h0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
