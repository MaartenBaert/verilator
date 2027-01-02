// -*- mode: C++; c-file-style: "cc-mode" -*-
//
// DESCRIPTION: Verilator: VHDL messages that were printed before a model was saved are not new
// after that
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2027 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

#include <verilated.h>
#include <verilated_save.h>

#include VM_PREFIX_INCLUDE

#include <memory>

static void step(VM_PREFIX* topp, int x, int w) {
    topp->x = x;
    topp->w = w;
    topp->eval();
    topp->contextp()->timeInc(1);
    VL_PRINTF("y %d\n", topp->y);
}

int main(int argc, char** argv) {
    const char* const filename = VL_STRINGIFY(TEST_OBJ_DIR) "/saved.vltsv";
    {
        const std::unique_ptr<VerilatedContext> contextp{new VerilatedContext};
        const std::unique_ptr<VM_PREFIX> topp{new VM_PREFIX{contextp.get(), ""}};
        step(topp.get(), 1, 1);
        step(topp.get(), 2, 1);
        VerilatedSave os;
        os.open(filename);
        os << *topp;
        os.close();
    }
    const std::unique_ptr<VerilatedContext> contextp{new VerilatedContext};
    const std::unique_ptr<VM_PREFIX> topp{new VM_PREFIX{contextp.get(), ""}};
    VerilatedRestore os;
    os.open(filename);
    os >> *topp;
    os.close();
    VL_PRINTF("restored\n");
    step(topp.get(), 2, 2);
    step(topp.get(), 3, 2);
    topp->final();
    VL_PRINTF("*-* All Finished *-*\n");
    return 0;
}
