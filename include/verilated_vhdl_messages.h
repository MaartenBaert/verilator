// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
//
// Code available from: https://verilator.org
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
///
/// \file
/// \brief Verilator: Runtime support for the messages in logic of VHDL
///
/// How often logic is evaluated depends on the schedule. A message in it is
/// only printed when its statement is reached with a text that it did not
/// have in the evaluation before.
///
//*************************************************************************

#ifndef VERILATOR_VERILATED_VHDL_MESSAGES_H_
#define VERILATOR_VERILATED_VHDL_MESSAGES_H_

#include "verilatedos.h"

#include "verilated_types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>

// What the messages of a process had to say in this evaluation and in the one before
class VlVhdlMessages final {
    using Keys = std::unordered_set<uint64_t>;
    // MEMBERS
    uint64_t m_evaluation = 1;  // Number of this evaluation
    uint64_t m_last = 0;  // Number of the last one that reached a message
    Keys m_these;  // Hashes of the messages that the last one reached, with their texts
    Keys m_before;  // Those of the evaluation before it

    // METHODS
    static uint64_t hashOf(const std::string& value) { return std::hash<std::string>{}(value); }
    static uint64_t hashOf(double value) { return std::hash<double>{}(value); }
    template <std::size_t N_Words>
    static uint64_t hashOf(const VlWide<N_Words>& value) {
        uint64_t result = 0;
        for (const EData word : value.m_storage) result = mix(result ^ word);
        return result;
    }
    template <typename T_Value>
    static uint64_t hashOf(T_Value value) {
        return static_cast<uint64_t>(value);
    }
    static uint64_t mix(uint64_t value) {
        value *= 0x9e3779b97f4a7c15ULL;
        return value ^ (value >> 32);
    }

public:
    // Start an evaluation. Mostly this is all that happens
    void start() { ++m_evaluation; }
    // Whether to print the message of a number, which the process gives to its statements, with
    // these arguments
    template <typename... T_Args>
    bool isNew(uint64_t number, const T_Args&... args) {
        if (m_last != m_evaluation) {
            m_before.clear();
            if (m_last + 1 == m_evaluation) m_before.swap(m_these);
            m_these.clear();
            m_last = m_evaluation;
        }
        uint64_t key = mix(number + 1);
        const int unused[] = {0, (key = mix(key ^ hashOf(args)), 0)...};
        (void)unused;
        return m_these.insert(key).second && !m_before.count(key);
    }
    // For --vhdl-all-messages
    template <typename... T_Args>
    bool isAny(const T_Args&...) {
        return true;
    }

#ifdef VERILATOR_VERILATED_SAVE_C_H_
    friend VerilatedSerialize& operator<<(VerilatedSerialize& os, const VlVhdlMessages& rhs) {
        os << rhs.m_evaluation << rhs.m_last;
        for (const Keys* const keysp : {&rhs.m_these, &rhs.m_before}) {
            os << static_cast<uint64_t>(keysp->size());
            for (const uint64_t key : *keysp) os << key;
        }
        return os;
    }
    friend VerilatedDeserialize& operator>>(VerilatedDeserialize& os, VlVhdlMessages& rhs) {
        os >> rhs.m_evaluation >> rhs.m_last;
        for (Keys* const keysp : {&rhs.m_these, &rhs.m_before}) {
            keysp->clear();
            uint64_t size = 0;
            os >> size;
            for (; size; --size) {
                uint64_t key = 0;
                os >> key;
                keysp->insert(key);
            }
        }
        return os;
    }
#endif
};

#endif
