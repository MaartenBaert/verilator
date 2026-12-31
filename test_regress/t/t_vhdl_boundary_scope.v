// DESCRIPTION: Verilator: names that only other scopes and architectures have
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Each architecture that is there has one name that fits
module Observe (
    input HIDDEN,
    input Q
);
  always @(HIDDEN or Q) begin
    #1 if (HIDDEN !== Q) $stop;
  end
endmodule

module State (
    input STATE,
    input d
);
  always @(STATE or d) begin
    #1 if (STATE !== d) $stop;
  end
endmodule

module Target (
    input D,
    input b
);
  wire Sum = D & b;
  if (1) begin : inner
    wire d = 1'b0;
  end
endmodule

package pkg;
  localparam [3:0] D = 4'd5;
  localparam [3:0] Q = 4'd6;
endpackage

module imports (
    output [3:0] sum
);
  import pkg::D;
  wire [3:0] Q;
  if (1) begin : inner
    import pkg::*;  // Its Q comes before the one of the module
    add add (.SUM(sum), .*);
  end
endmodule

package select_pkg;
  localparam [1:0] TAP = 2'b01;
  localparam [1:0] tap = 2'b10;
  typedef struct packed {
    logic [1:0] TAP;
    logic [1:0] tap;
  } both_t;
  localparam both_t both = 4'b0110;
endpackage

class Select;
  localparam [1:0] TAP = 2'b01;
  localparam [1:0] tap = 2'b10;
endclass

parameter int ARRAY[4] = '{1, 2, 3, 4};

module Values (
    input int iterators,
    input int others,
    input [3:0] labels,
    input tap
);
  always @(iterators or others or labels or tap) begin
    #1 if (iterators !== 50 || others !== (tap ? 10 : 0) || labels !== {4{tap}}) $stop;
  end
endmodule

module other_language (
    input value
);
  wire Value = value;
endmodule

module Paths (
    input [6:0] value,
    input [2:0] hierarchy
);
  always @(value or hierarchy) begin
    #1 if (value !== {7{value[0]}} || hierarchy !== {3{value[0]}}) $stop;
  end
endmodule

module names (
    output [1:0] q
);
  wire \TOP.name = 1'b0;
  wire name = 1'b1;
  sink s (
      .q(q[0]),
      .*
  );
  if (1) begin : inner
    wire \TOP.name = 1'b1;  // It is not name, which the outer scope has
    sink s (
        .q(q[1]),
        .*
    );
  end
endmodule

module t;
  reg d = 1'b0;
  wire [1:0] n;
  names names (.q(n));
  wire [3:0] sum;
  imports imports (.sum(sum));
  wire [3:0] r;
  wire [2:0] s;

  if (1) begin : active
    wire q;
    if (1) begin : deeper
      leaf u (.*);
    end
    if (1) begin : sibling
      wire D = 1'b0, Q = 1'b0;
    end
    assign s[0] = q;
  end
  if (1) begin : unrelated
    wire D = 1'b0, Q = 1'b0;
  end
  for (genvar i = 1; i < 3; ++i) begin : many
    wire Q;
    value u (.*);
    assign s[i] = Q;
  end
  task work;
    reg D;
    D = 1'b1;
  endtask

  both both (.d(d), .q1(r[0]), .q2(r[1]), .q3(r[2]), .q4(r[3]));
  Target target (.D(d), .b(1'b1));

  bind leaf Observe observe (.HIDDEN(HIDDEN), .*);
  bind value State states (.STATE(STATE[0]), .*);
  bind Target watch watch (.*);
  bind leaf watch_tap watch_tap (.*);  // An entity in an entity
  // Only the first name of a path is one of the entity: here TAP, and the label below
  bind tapped Paths paths (
      .value({
        TAP ^ select_pkg::TAP[1],
        TAP ^ select_pkg::TAP[1:1],
        TAP ^ !select_pkg::both.TAP[0],
        TAP ^ select_pkg::both.TAP[1],
        TAP ^ Select::TAP[1],
        TAP ^ (select_pkg::TAP[TAP] ^ !TAP),
        TAP
      }),
      .hierarchy({below.d, below.q, TAP})
  );

  // An iterator hides what the entity and the architecture have with exactly that name. A label
  // finds the instance of the architecture, not one in a block or further out
  bind tapped Values values (
      .iterators(ARRAY.sum(d) with (d)
          + ARRAY.sum(Tap) with (Tap)
          + ARRAY.sum(limit) with (limit)
          + ARRAY.sum() with (item)
          + ARRAY.sum(d) with (ARRAY.sum(limit) with (int'(d == 1 && limit > 0) * limit))),
      .others(ARRAY.sum(d) with (TAP ? d : 0)),
      .labels({Below.q, BELOW.d, below.d, Vector.Value}),
      .tap(TAP)
  );
  leaf below (
      .d(!d),
      .q()
  );
  leaf Below (
      .d(!d),
      .q()
  );

  initial begin
    repeat (4) begin
      #5;
      if (sum !== 4'd11 || n !== 2'b01 || r !== {d, d, !d, d} || s !== {3{d}}) $stop;
      d = !d;
    end
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
