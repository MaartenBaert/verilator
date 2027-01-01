// -*- mode: C++; c-file-style: "cc-mode" -*-
//
// DESCRIPTION: Verilator: wide output ports with constant values
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

#include VM_PREFIX_INCLUDE

#include <cstdint>
#include <cstdio>
#include <functional>

constexpr int WORDS = 4096 / 32;

int s_fails = 0;

#ifdef SYSTEMC_VERSION
using Port = sc_core::sc_signal<sc_dt::sc_bv<4096>>;
uint32_t wordOf(const Port& port, int i) { return port.read().get_word(i); }
#else
using Port = VlWide<WORDS>;
uint32_t wordOf(const Port& port, int i) { return port[i]; }
#endif

void check(const char* what, const Port& port, const std::function<uint32_t(int)>& expected) {
    for (int i = 0; i < WORDS; ++i) {
        if (wordOf(port, i) == expected(i)) continue;
        std::printf("%%Error: %s: word %d is %08x, expected %08x\n", what, i, wordOf(port, i),
                    expected(i));
        ++s_fails;
    }
}

//! An input whose bit 0 is `low`
uint32_t inputWord(int i, bool low) { return (i * 0x01234567U & ~1U) | (!i && low ? 1 : 0); }

#ifdef SYSTEMC_VERSION
int sc_main(int, char**) {
    sc_core::sc_signal<bool> clk;
    Port d, zeros, one, gated, reg;
    VM_PREFIX* const topp = new VM_PREFIX{"top"};
    topp->clk(clk);
    topp->d(d);
    topp->zeros(zeros);
    topp->one(one);
    topp->gated(gated);
    topp->reg(reg);
    const auto step = [&](bool clock, bool low) {
        sc_dt::sc_bv<4096> value;
        for (int i = 0; i < WORDS; ++i) value.set_word(i, inputWord(i, low));
        d.write(value);
        clk.write(clock);
        sc_core::sc_start(1, sc_core::SC_NS);
    };
#else
int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    VM_PREFIX* const topp = new VM_PREFIX;
    const Port& zeros = topp->zeros;
    const Port& one = topp->one;
    const Port& gated = topp->gated;
    const Port& reg = topp->reg;
    const auto step = [&](bool clock, bool low) {
        for (int i = 0; i < WORDS; ++i) topp->d[i] = inputWord(i, low);
        topp->clk = clock;
        topp->eval();
    };
#endif
    const auto none = [](int) { return 0U; };
    const auto all = [](int) { return ~0U; };
    const auto input = [](int i) { return inputWord(i, false); };
    const auto checkConstants = [&]() {
        check("zeros", zeros, none);
        check("one", one, [](int i) { return i ? 0U : 0x80U; });
    };
    const auto checkGated = [&](bool low) {
        check("gated", gated,
              [&](int i) { return inputWord(i, low) ^ (i == WORDS - 1 ? 0x7fffffffU : ~0U); });
    };
    step(false, false);
    checkConstants();
    checkGated(false);
    check("reg at the start", reg, all);
    step(true, false);
    checkConstants();
    check("gated", gated, none);
    check("reg with the input", reg, input);
    step(false, true);
    checkGated(true);
    check("reg that waits", reg, input);
    step(true, true);
    checkConstants();
    check("gated", gated, none);
    check("reg that is cleared", reg, none);

    topp->final();
    delete topp;
    if (s_fails) return 1;
    std::printf("*-* All Finished *-*\n");
    return 0;
}
