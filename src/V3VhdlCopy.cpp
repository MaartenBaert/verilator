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

#include "V3PchAstMT.h"

#include "V3VhdlCopy.h"

#include "V3File.h"
#include "V3Global.h"
#include "V3ThreadPool.h"

namespace {
double s_otherCpuTime = 0.0;  // See v3VhdlOtherCpuTime()
}  // namespace

double v3VhdlOtherCpuTime() { return s_otherCpuTime; }

#ifndef _WIN32

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <poll.h>
#include <unistd.h>

#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

namespace {

constexpr char REAL = '!';  // The copy asks to be the real run
constexpr char GIVEN_UP = '.';  // The copy has written all of its report

void writeAll(int fd, const std::string& text) {
    for (std::size_t done = 0; done < text.size();) {
        const ssize_t put = write(fd, text.data() + done, text.size() - done);
        if (put < 0 && errno == EINTR) continue;
        if (put <= 0) return;  // As for a stream, nobody can be told
        done += static_cast<std::size_t>(put);
    }
}

//! Append what there is to read. False at the end.
bool readSome(int fd, std::string& text) {
    std::array<char, 4096> buf;
    const ssize_t got = read(fd, buf.data(), buf.size());
    if (got > 0) text.append(buf.data(), static_cast<std::size_t>(got));
    return got > 0 || (got < 0 && errno == EINTR);
}

//! Processor time in seconds of this process and of those it has waited for
double cpuTime() {
    double seconds = 0.0;
    for (const auto who : {RUSAGE_SELF, RUSAGE_CHILDREN}) {
        rusage usage;
        if (getrusage(who, &usage)) continue;
        for (const timeval& time : {usage.ru_utime, usage.ru_stime}) {
            seconds += static_cast<double>(time.tv_sec) + static_cast<double>(time.tv_usec) / 1e6;
        }
    }
    return seconds;
}

//! Signals that end the original also end its copy
class SignalsToCopy final {
    static constexpr std::array<int, 4> s_signals{{SIGHUP, SIGINT, SIGQUIT, SIGTERM}};
    static volatile std::sig_atomic_t s_pid;  // Where they go
    static volatile std::sig_atomic_t s_received;  // The last one
    std::array<struct sigaction, 4> m_old;  // What they did before

    static void pass(int signal) {
        s_received = signal;
        kill(static_cast<pid_t>(s_pid), signal);
    }

public:
    explicit SignalsToCopy(pid_t pid) {
        s_pid = static_cast<std::sig_atomic_t>(pid);
        struct sigaction action;
        std::memset(&action, 0, sizeof(action));
        action.sa_handler = pass;
        for (std::size_t i = 0; i < s_signals.size(); ++i) {
            sigaction(s_signals[i], nullptr, &m_old[i]);
            if (m_old[i].sa_handler != SIG_IGN) sigaction(s_signals[i], &action, nullptr);
        }
    }
    ~SignalsToCopy() {
        for (std::size_t i = 0; i < s_signals.size(); ++i) {
            sigaction(s_signals[i], &m_old[i], nullptr);
        }
    }
    static int received() { return s_received; }
};
constexpr std::array<int, 4> SignalsToCopy::s_signals;
volatile std::sig_atomic_t SignalsToCopy::s_pid = 0;
volatile std::sig_atomic_t SignalsToCopy::s_received = 0;

//! End this process as its copy did, which `status` of waitpid() tells
[[noreturn]] void endAs(int status) {
    if (WIFEXITED(status)) _exit(WEXITSTATUS(status));
    const int signal = WTERMSIG(status);  // A signal alone is such a status, too
    const rlimit noCore{0, 0};  // The one of the copy is of use
    setrlimit(RLIMIT_CORE, &noCore);
    std::signal(signal, SIG_DFL);
    raise(signal);
    _exit(128 + signal);
}

// LCOV_EXCL_START  // Only without the resources of the system
void openFailed(const std::string& call) {
    v3fatal("Cannot copy the process to find the generics that Verilog sets, as "
            << call << " failed: " << std::strerror(errno)
            << ". With --vhdl-instances this is not needed.");
}
// LCOV_EXCL_STOP

//! If both outputs are the same file, one pipe keeps the order
bool sameFile(int fd1, int fd2) {
    struct stat stat1;
    struct stat stat2;
    return !fstat(fd1, &stat1) && !fstat(fd2, &stat2) && stat1.st_dev == stat2.st_dev
           && stat1.st_ino == stat2.st_ino;
}

}  // namespace

//######################################################################
// V3VhdlCopy

void V3VhdlCopy::openPipes() {
    for (Output& output : m_outputs) {
        if (&output != &m_outputs[0] && sameFile(output.fd, m_outputs[0].fd)) {
            output.writeFd = m_outputs[0].writeFd;
            continue;
        }
        std::array<int, 2> fds;
        if (pipe(fds.data())) openFailed("pipe()");
        output.readFd = fds[0];
        output.writeFd = fds[1];
        fcntl(output.readFd, F_SETFL, O_NONBLOCK);
        for (const int fd : fds) fcntl(fd, F_SETFD, FD_CLOEXEC);
    }
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, m_sockets.data())) openFailed("socketpair()");
    for (const int fd : m_sockets) fcntl(fd, F_SETFD, FD_CLOEXEC);
}

void V3VhdlCopy::closePipes() {
    for (Output& output : m_outputs) {
        if (output.readFd >= 0) close(output.readFd);
        if (output.readFd >= 0) close(output.writeFd);
    }
}

void V3VhdlCopy::enterCopy(pid_t originalPid) {
#ifdef __linux__
    prctl(PR_SET_PDEATHSIG, SIGKILL);  // If the original gets a signal that it cannot pass
#endif
    if (getppid() != originalPid) _exit(1);
    close(m_sockets[0]);
    // Else the first output chooses how it is buffered, and that is for a pipe
    if (isatty(STDOUT_FILENO)) std::setvbuf(stdout, nullptr, _IOLBF, BUFSIZ);
    for (Output& output : m_outputs) { output.savedFd = fcntl(output.fd, F_DUPFD_CLOEXEC, 3); }
    for (const Output& output : m_outputs) dup2(output.writeFd, output.fd);
    closePipes();
    // The threads of the pool are only in the original. The pool keeps them, as they cannot
    // be ended here.
    static const V3ThreadPool* const s_oldPoolp = v3Global.threadPoolp();
    (void)s_oldPoolp;
    v3Global.threadPoolp(nullptr);
    v3Global.threadPoolp(new V3ThreadPool{v3Global.opt.verilateJobs()});
}

//! Read what the copy has written so far
void V3VhdlCopy::readOutputs() {
    for (Output& output : m_outputs) {
        if (output.readFd < 0) continue;
        while (readSome(output.readFd, output.held)) {}
    }
}

void V3VhdlCopy::releaseOutputs() {
    readOutputs();
    for (Output& output : m_outputs) {
        writeAll(output.fd, output.held);
        output.held.clear();
    }
}

int V3VhdlCopy::waitForEnd() const {
    int status = 0;
    while (waitpid(m_pid, &status, 0) < 0 && errno == EINTR) {}
    return status;
}

V3VhdlCopy::V3VhdlCopy() {
    m_outputs[0].fd = STDOUT_FILENO;
    m_outputs[1].fd = STDERR_FILENO;
    openPipes();
    const pid_t originalPid = getpid();
    s_otherCpuTime = cpuTime();  // For the copy
    // Nothing is flushed: only the copy, if it is the real run, writes what is in the buffers
    m_pid = fork();
    if (m_pid < 0) openFailed("fork()");
    if (!m_pid) enterCopy(originalPid);
}

std::string V3VhdlCopy::wait(VInFilter* filterp) {
    const std::unique_ptr<SignalsToCopy> signalsp{new SignalsToCopy{m_pid}};
    for (const Output& output : m_outputs) {
        if (output.readFd >= 0) close(output.writeFd);
    }
    close(m_sockets[1]);
    std::string report;
    std::array<pollfd, 3> polls{{{m_sockets[0], POLLIN, 0},
                                 {m_outputs[0].readFd, POLLIN, 0},
                                 {m_outputs[1].readFd, POLLIN, 0}}};
    while (true) {
        if (poll(polls.data(), polls.size(), -1) < 0) continue;  // A signal
        readOutputs();
        for (std::size_t i = 1; i < polls.size(); ++i) {
            if (polls[i].revents & (POLLHUP | POLLERR)) polls[i].fd = -1;
        }
        if (!polls[0].revents) continue;
        if (!readSome(m_sockets[0], report)) break;
        if (report[0] != REAL) continue;
        releaseOutputs();
        // All files have been read. Only this process can tell whether --pipe-filter failed, and
        // then this ends it.
        filterp->~VInFilter();
        writeAll(m_sockets[0], {REAL});
        break;
    }
    const int status = waitForEnd();
    close(m_sockets[0]);
    if (!report.empty() && report.back() == GIVEN_UP && WIFEXITED(status)) {
        if (const int signal = SignalsToCopy::received()) endAs(signal);
        for (const Output& output : m_outputs) {
            if (output.readFd >= 0) close(output.readFd);
        }
        report.pop_back();
        return report;
    }
    releaseOutputs();
    endAs(status);
}

void V3VhdlCopy::giveUp(const std::string& report) const {
    writeAll(m_sockets[1], report + GIVEN_UP);
    _exit(0);  // Without flushing files or destructors
}

void V3VhdlCopy::goOn() {
    writeAll(m_sockets[1], {REAL});
    std::string answer;
    while (answer.empty() && readSome(m_sockets[1], answer)) {}
    if (answer.empty()) _exit(1);  // The original has ended
    close(m_sockets[1]);
    for (const Output& output : m_outputs) {
        dup2(output.savedFd, output.fd);
        close(output.savedFd);
    }
}

#endif  // _WIN32
