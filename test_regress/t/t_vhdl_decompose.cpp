// -*- mode: C++; c-file-style: "cc-mode" -*-
//
// DESCRIPTION: Verilator: VHDL records and arrays become separate variables
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2027 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

#include <verilated.h>
#include <verilated_vcd_c.h>

#include VM_PREFIX_INCLUDE
#ifdef TEST_FORCE
#include VM_PREFIX_ROOT_INCLUDE
constexpr int FIRST = 100, LAST = 120;
#else
constexpr int FIRST = 0, LAST = 200;
#endif

#include <memory>

#ifdef TEST_SAVE
#include <verilated_save.h>
#endif

static const std::string s_dir = VL_STRINGIFY(TEST_OBJ_DIR);

//! Save, do some other steps, and restore: the rest has to be as if nothing happened
static void saveRestore(VM_PREFIX* topp) {
#ifdef TEST_SAVE
    {
        VerilatedSave os;
        os.open(s_dir + "/saved.vltsv");
        os << *topp;
    }
    for (int i = 0; i < 14; ++i) {
        topp->clk = i % 2;
        topp->eval();
    }
    VerilatedRestore os;
    os.open(s_dir + "/saved.vltsv");
    os >> *topp;
#endif
}

//! Force a record to a pattern for some steps
static void force(VM_PREFIX* topp, int step) {
#ifdef TEST_FORCE
    auto* const rootp = topp->rootp;
    for (int i = 0; i < 7; ++i) {
        const uint32_t mask = i < 6 ? ~0U : 0xffff;
        rootp->t__DOT__old__VforceEn[i] = step >= 104 && step < 113 ? mask : 0;
        rootp->t__DOT__old__VforceVal[i] = 0x12345678 * (i + 1) & mask;
    }
#endif
}

int main(int argc, char** argv) {
    const std::unique_ptr<VerilatedContext> contextp{new VerilatedContext};
    contextp->commandArgs(argc, argv);
    contextp->traceEverOn(true);
    const std::unique_ptr<VM_PREFIX> topp{new VM_PREFIX{contextp.get()}};
    VerilatedVcdC trace;
    topp->trace(&trace, 99);
    trace.open((s_dir + "/simx.vcd").c_str());
    for (int i = 0; i <= 200; ++i) {
        topp->clk = i % 2;
        force(topp.get(), i);
        topp->eval();
        if (i >= FIRST && i <= LAST) trace.dump(contextp->time());
        contextp->timeInc(1);
        if (i == 60) saveRestore(topp.get());
    }
    topp->final();
    trace.close();
    return 0;
}
