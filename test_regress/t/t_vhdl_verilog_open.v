// DESCRIPTION: Verilator: inputs of VHDL entities that Verilog leaves open
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module star (
    output [7:0] q,
    output [15:0] v
);
  wire ce = 1'b0;
  // Has no signal for the other inputs
  opened #(.n(3)) u (.*);
endmodule

module t;
  wire [7:0] q[8];
  wire [15:0] v[8];
  reg ce = 1'b0;
  reg [3:0] d = 4'd2;
  opened base (
      .q(q[0]),
      .v(v[0])
  );
  opened #(
      .n(5)
  ) set (
      .q(q[1]),
      .v(v[1])
  );
  // Same as without the pins
  opened #(
      .n(5)
  ) empty (
      .ce(),
      .d(),
      .c(),
      .i(),
      .r(),
      .q(q[2]),
      .v(v[2])
  );
  star star (
      .q(q[3]),
      .v(v[3])
  );
  // The default does not get into the signals
  opened base_connected (
      .ce(ce),
      .d(d),
      .q(q[4]),
      .v(v[4])
  );
  opened #(
      .n(5)
  ) connected (
      .ce(ce),
      .d(d),
      .q(q[5]),
      .v(v[5])
  );
  opened #(
      .n(2)
  ) many[1:0] (
      .q({q[7], q[6]}),
      .v({v[7], v[6]})
  );
  initial begin
    #1;
    if (q[0] !== 8'h91 || v[0] !== 16'h6828) $stop;
    if (q[1] !== 8'h91 || v[1] !== 16'h6a2a) $stop;
    if (q[2] !== q[1] || v[2] !== v[1]) $stop;
    if (q[3] !== 8'h90 || v[3] !== 16'h6626) $stop;
    if (q[4] !== 8'h20 || v[4] !== v[0]) $stop;
    if (q[5] !== 8'h20 || v[5] !== v[1]) $stop;
    if (q[6] !== 8'h91 || v[6] !== 16'h6424) $stop;
    if (q[7] !== q[6] || v[7] !== v[6]) $stop;
    if (ce !== 1'b0 || d !== 4'd2) $stop;
    ce = 1'b1;
    #1;
    if (q[4] !== 8'h21 || q[5] !== 8'h21) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
