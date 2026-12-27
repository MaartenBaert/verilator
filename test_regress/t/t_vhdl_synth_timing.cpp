// DESCRIPTION: Verilator: VHDL simulated as synthesized
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include <verilated.h>

#include <cstdio>
#include <memory>

// clang-format off
#include VM_PREFIX_INCLUDE
#include "TestCheck.h"
// clang-format on

int errors = 0;

int main(int argc, char** argv) {
    const std::unique_ptr<VerilatedContext> contextp{new VerilatedContext};
    contextp->commandArgs(argc, argv);
    const std::unique_ptr<VM_PREFIX> topp{new VM_PREFIX{contextp.get()}};
    const auto step = [&](int clk, int a, int b, int rst) {
        topp->clk = clk;
        topp->a = a;
        topp->b = b;
        topp->rst = rst;
        topp->eval();
        contextp->timeInc(1);
    };
    step(0, 0, 0, 0);
    int previous = 0;  // Value of a at the last rising edge
    for (int cycle = 1; cycle < 40; ++cycle) {
        const int a = (cycle * 7 + 3) & 15;
        const int b = (cycle * 5) & 15;
        step(0, a, 0, 0);
        step(0, a, b, 0);  // b alone changes
        TEST_CHECK_EQ(topp->missing, a ^ b);
        step(1, a, b, 0);
        TEST_CHECK_EQ(topp->missing_rst, a);
        // The registers of a copied clock sample along with those of the clock
        TEST_CHECK_EQ(topp->copied, previous);
        TEST_CHECK_EQ(topp->instance, previous);
        TEST_CHECK_EQ(topp->own, (cycle - 1) & 15);
        previous = a;
        if (cycle % 8 == 0) {
            step(1, a, b, 1);  // No clock edge
            TEST_CHECK_EQ(topp->missing_rst, 5);
            previous = 0;
            step(1, a, b, 0);
        }
    }
    topp->final();
    if (!errors) printf("*-* All Finished *-*\n");
    return errors != 0;
}
