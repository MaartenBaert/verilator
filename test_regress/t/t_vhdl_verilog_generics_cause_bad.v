// DESCRIPTION: Verilator: error that gives a generic of a VHDL entity a wrong value
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  function integer width(input integer x);
    begin
      width = 0;
      while (x > 0) width = width;
    end
  endfunction
  // The width becomes 0, which the entity does not accept
  counter #(.WIDTH(width(3))) u (
      .clk(clk),
      .q()
  );
endmodule
