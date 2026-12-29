// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0x exp=%0x (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

// verilator lint_off WIDTH
// verilator lint_off ASCRANGE

// IEEE 1800-2023 7.4.1: a packed array declared as signed is signed as a whole, but its elements
// are not, unless they are of a named type declared as signed. Selecting an element must not
// change the type of the array, and a size cast uses the sign and width of the array (6.24.1).

module t;
  typedef logic signed [1:0] s2_t;
  typedef logic signed [3:0][1:0] sa_t;

  // 'first' is used before an element of a variable of that type is selected, and 'second' after it.
  logic signed [3:0][1:0] first = 8'hb7;
  logic signed [3:0][1:0] second = 8'hb7;
  logic signed [1:0][1:0][1:0] deep = 8'hb7;
  s2_t [3:0] elements = 8'hb7;
  sa_t [1:0] arrays = 16'hb7b7;
  logic signed [1:0][6:3] offset = 8'hb1;
  logic signed [2:3][3:6] ascending = 8'hb1;
  logic signed [1:0][4:3][7:6] offsets = 8'hb1;

  logic [15:0] v;
  int i = 3;

  initial begin
    #1;
    v = first;
    `checkh(v, 16'hffb7);
    v = 12'(first);
    `checkh(v, 16'hffb7);
    v = second[i];
    `checkh(v, 16'h2);
    v = second;
    `checkh(v, 16'hffb7);
    v = 12'(second);
    `checkh(v, 16'hffb7);
    `checkh(first < 0, 1'b1);
    `checkh(second < 0, 1'b1);

    // A slice of more dimensions
    v = deep[1];
    `checkh(v, 16'hb);
    v = 12'(deep[1]);
    `checkh(v, 16'hb);
    v = 12'(deep);
    `checkh(v, 16'hffb7);

    // Here the elements are signed, but the array is not
    v = elements[3];
    `checkh(v, 16'hfffe);
    v = 4'(elements[3]);
    `checkh(v, 16'hfffe);
    v = elements;
    `checkh(v, 16'hb7);
    v = 12'(elements);
    `checkh(v, 16'hb7);
    v = 8'(elements);
    `checkh(v, 16'hb7);

    // The operand is calculated in the width of the array, not that of an element
    v = {14'd0, 2'(elements >> i)};
    `checkh(v, 16'h2);
    v = {14'd0, 2'(second >> 4)};
    `checkh(v, 16'h3);
    v = {14'd0, 2'(elements / 8'd16)};
    `checkh(v, 16'h3);

    // An element keeps its declared range
    `checkh({offset[1][3], offset[1][4], offset[1][5], offset[1][6]}, 4'b1101);
    `checkh(offset[1][i], 1'b1);
    `checkh(offset[1][6:5], 2'b10);
    `checkh({ascending[2][3], ascending[2][4], ascending[2][5], ascending[2][6]}, 4'b1011);
    `checkh({offsets[1][3][6], offsets[1][3][7], offsets[1][4][6]}, 3'b110);
    `checkh($left(offset[1]), 6);
    `checkh($right(offset[1]), 3);
    `checkh($left(ascending[2]), 3);
    `checkh($increment(ascending[2]), -1);
    `checkh($left(offsets[1][3]), 7);
    v = offset;
    `checkh(v, 16'hffb1);
    v = 12'(offset);
    `checkh(v, 16'hffb1);

    // An unsigned array of signed arrays of unsigned elements
    v = arrays[1];
    `checkh(v, 16'hffb7);
    v = 12'(arrays[1]);
    `checkh(v, 16'hffb7);
    v = arrays[1][3];
    `checkh(v, 16'h2);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
