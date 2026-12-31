// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Copies of the process that try something
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************

#ifndef VERILATOR_V3VHDLCOPY_H_
#define VERILATOR_V3VHDLCOPY_H_

#include "config_build.h"
#include "verilatedos.h"

#ifndef _WIN32

#include <array>
#include <string>

#include <sys/types.h>

class VInFilter;

//! A copy of the process, made by fork(), which is alive in both. Its output goes into pipes, and
//! the original keeps it until it is known to be that of the real run. That is so if the copy asks
//! for it with goOn(), or if it ends in any other way than by giveUp().
class V3VhdlCopy final {
    // TYPES
    struct Output final {
        int fd = -1;  // The real one, stdout or stderr
        int savedFd = -1;  // The same, in the copy
        int readFd = -1;
        int writeFd = -1;
        std::string held;
    };

    // STATE
    std::array<Output, 2> m_outputs;
    std::array<int, 2> m_sockets{{-1, -1}};  // Of the original and of the copy
    pid_t m_pid = 0;  // Of the copy, 0 in that

    // METHODS
    void openPipes();
    void closePipes();
    void enterCopy(pid_t originalPid);
    void readOutputs();
    void releaseOutputs();
    int waitForEnd() const;

public:
    // CONSTRUCTORS
    //! Make the copy, and return in both
    V3VhdlCopy();

    // METHODS
    bool isCopy() const { return !m_pid; }
    //! For the original: what the copy gives up with. If the copy is the real run, this does not
    //! return, and the process ends as that does.
    std::string wait(VInFilter* filterp);
    //! For the copy: end, as if it had never been there
    [[noreturn]] void giveUp(const std::string& report) const;
    //! For the copy: it is the real run from here on
    void goOn();
};

#endif

//! Processor time in seconds of the processes that this one is a copy of, and of their other
//! copies
double v3VhdlOtherCpuTime();

#endif  // Guard
