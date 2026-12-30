// DESCRIPTION: Verilator: tristate inout port with other bounds than the net
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module pad (
    input oe,
    input [3:0] d,
    inout [4:1] io
);
  assign io = oe ? d : 4'bz;
endmodule

module t;
  wire [3:0] io;
  reg [1:0] oe;
  reg [3:0] d;

  pad u_pad (
      .oe(oe[1]),
      .d(~d),
      .io(io)
  );
  // Another driver of the same net
  assign io = oe[0] ? d : 4'bz;

  initial begin
    for (int i = 0; i < 16; i++) begin
      d = i[3:0];
      oe = 2'b01;
      #1;
      if (io !== d) $stop;
      oe = 2'b10;
      #1;
      if (io !== ~d) $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
