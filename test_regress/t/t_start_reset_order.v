// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// A block that a reset at the start loads with values reads what they were before the block, as
// '<=' means. That does not depend on the order of the assignments, nor on optimizations.

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0x exp=%0x (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module direct (
    input clk,
    input rst,
    input [7:0] d
);
  logic [7:0] q1 = 0, o1 = 0, q2 = 0, o2 = 0;
  logic [7:0] a = 1, b = 2;
  logic [7:0] v = 8'h35, v_o = 0;
  logic [7:0] mem[4] = '{8'h10, 8'h11, 8'h12, 8'h13};
  logic [7:0] mem_o = 0;
  logic [1:0] index = 1, index_o = 0;
  logic cond = 1;
  logic [7:0] cond_o = 0;
  logic [7:0] now = 0, p = 9, p_o = 0;
  logic [3:0] rot = 4'b0110;
  logic [7:0] n = 0, m = 0, k = 0;
  // Both orders
  always @(posedge clk or posedge rst)
    if (rst) begin q1 <= 1; o1 <= q1; end
    else begin q1 <= d; o1 <= d; end
  always @(posedge clk or posedge rst)
    if (rst) begin o2 <= q2; q2 <= 1; end
    else begin q2 <= d; o2 <= d; end
  always @(posedge clk or posedge rst)
    if (rst) begin a <= b; b <= a; end
    else begin a <= d; b <= d; end
  // Parts of a vector
  always @(posedge clk or posedge rst)
    if (rst) begin v[3:0] <= v[7:4]; v[7:4] <= v[3:0]; v_o <= v; end
    else v <= d;
  // An array, and an index
  always @(posedge clk or posedge rst)
    if (rst) begin
      index <= 2; mem[index] <= mem[3]; mem[3] <= mem[index]; mem_o <= mem[index]; index_o <= index;
    end
    else mem_o <= d;
  // A condition
  always @(posedge clk or posedge rst)
    if (rst) begin cond <= 0; if (cond) cond_o <= 8'h77; else cond_o <= 8'h11; end
    else cond_o <= d;
  // What '=' assigns has its new value
  /* verilator lint_off BLKSEQ */
  always @(posedge clk or posedge rst)
    if (rst) begin p <= 8'h42; now = p; now = now + 1; p_o <= now + p; end
    else begin now = d; p <= now; p_o <= d; end
  /* verilator lint_on BLKSEQ */
  // A loop
  always @(posedge clk or posedge rst)
    if (rst) for (int i = 0; i < 4; ++i) rot[i] <= rot[(i + 1) % 4];
    else rot <= d[3:0];
  // Counts, once
  always @(posedge clk or posedge rst) if (rst) begin if (n < 10) n <= n + 2; end else n <= d;
  always @(posedge clk or posedge rst) if (rst) begin if (k < 10) m <= m + 2; end else m <= d;
  always @(posedge clk or posedge rst) if (rst) begin if (m < 20) k <= k + 2; end else k <= d;

  task check();
    `checkh(q1, 1); `checkh(o1, 0);
    `checkh(q2, 1); `checkh(o2, 0);
    `checkh(a, 2); `checkh(b, 1);
    `checkh(v, 8'h53); `checkh(v_o, 8'h35);
    `checkh(mem[0], 8'h10); `checkh(mem[1], 8'h13); `checkh(mem[2], 8'h12); `checkh(mem[3], 8'h11);
    `checkh(mem_o, 8'h11); `checkh(index, 2); `checkh(index_o, 1);
    `checkh(cond, 0); `checkh(cond_o, 8'h77);
    `checkh(now, 8'h0a); `checkh(p, 8'h42); `checkh(p_o, 8'h13);
    `checkh(rot, 4'b0011);
    `checkh(n, 2); `checkh(m, 2); `checkh(k, 2);
  endtask
endmodule

// The values come from the registers of the block through other logic
module through (
    input clk,
    input rst,
    input d
);
  logic q1 = 0, o1 = 0, q2 = 0, o2 = 0, q3 = 0, o3 = 0, q4 = 0, o4 = 0;
  wire w1 = ~q1;
  wire w2 = ~q2;
  wire w3 = q3;
  wire w4 = q4;
  always @(posedge clk or posedge rst)
    if (rst) begin q1 <= 1; o1 <= w1; end
    else begin q1 <= d; o1 <= d; end
  always @(posedge clk or posedge rst)
    if (rst) begin o2 <= w2; q2 <= 1; end
    else begin q2 <= d; o2 <= d; end
  always @(posedge clk or posedge rst)
    if (rst) begin q3 <= 1; o3 <= w3; end
    else begin q3 <= d; o3 <= d; end
  always @(posedge clk or posedge rst)
    if (rst) begin o4 <= w4; q4 <= 1; end
    else begin q4 <= d; o4 <= d; end

  task check();
    `checkh({q1, q2, q3, q4}, 4'b1111);
    `checkh({o1, o2, o3, o4}, 4'b1100);
  endtask
endmodule

module t;
  logic clk = 0;
  logic rst;
  logic [7:0] d = 8'h5a;
  direct u_direct (.*);
  through u_through (.d(d[0]), .*);
  // One block that reads its other reset, and one that reads both that and a value
  logic set_n = 0;
  logic [7:0] s1 = 0, s2 = 0, s3 = 0;
  always @(posedge clk or posedge rst or negedge set_n)
    if (!set_n) if (rst) s1 <= 3; else s1 <= 4; else if (rst) s1 <= 5; else s1 <= d;
  always @(posedge clk or posedge rst or negedge set_n)
    if (!set_n) begin s2 <= rst ? 8'd3 : 8'd4; s3 <= s2; end
    else if (rst) s2 <= 5;
    else s2 <= d;
  // The reset never ends
  logic x = 0, y = 0;
  always @(posedge clk or posedge 1'b1) if (1'b1) begin x <= 1; y <= x; end else y <= d[0];

  initial begin
    rst = 1;
    #1;
    u_direct.check();
    u_through.check();
    `checkh({x, y}, 2'b10);
    `checkh(s1, 3); `checkh(s2, 3); `checkh(s3, 0);
    rst = 0;
    #1;
    u_direct.check();
    u_through.check();
    clk = 1;
    #1;
    `checkh(u_direct.q1, 8'h5a);
    `checkh(u_direct.o2, 8'h5a);
    `checkh(u_direct.mem_o, 8'h5a);
    `checkh(u_direct.n, 8'h5a);
    `checkh({u_through.o1, u_through.o2}, 2'b00);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
