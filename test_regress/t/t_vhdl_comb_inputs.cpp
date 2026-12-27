// -*- mode: C++; c-file-style: "cc-mode" -*-
//
// DESCRIPTION: Verilator: VHDL process between an input port and a register
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3,
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

#include <verilated.h>

#include VM_PREFIX_INCLUDE

#include <cstdio>
#include <memory>

int main(int argc, char** argv) {
    const std::unique_ptr<VerilatedContext> contextp{new VerilatedContext};
    contextp->commandArgs(argc, argv);
    const std::unique_ptr<VM_PREFIX> topp{new VM_PREFIX{contextp.get()}};

    int fails = 0;
    const auto check = [&](const char* name, int actual, int expected) {
        if (actual == expected) return;
        std::printf("%%Error: %s=%d expected %d\n", name, actual, expected);
        ++fails;
    };

    topp->clk = 0;
    topp->d = 1;
    topp->eval();
    const int edges = topp->edges;

    // The input is stable at the edge
    topp->clk = 1;
    topp->eval();
    check("stable q", topp->q, 10);
    topp->clk = 0;
    topp->eval();
    check("edges", topp->edges - edges, 1);

    // The input changes together with the clock. Every path from it to a register has the new
    // value, as in SystemVerilog.
    topp->clk = 1;
    topp->d = 2;
    topp->eval();
    check("changing q", topp->q, 20);
    check("changing q_direct", topp->q_direct, 2);
    check("changing q_assigned", topp->q_assigned, 20);
    check("changing q_own", topp->q_own, 15);

    topp->final();
    if (fails) return 1;
    std::printf("*-* All Finished *-*\n");
    return 0;
}
