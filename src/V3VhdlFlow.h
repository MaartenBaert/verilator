// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend: state of a walk in execution order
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

#ifndef VERILATOR_V3VHDLFLOW_H_
#define VERILATOR_V3VHDLFLOW_H_

#include "config_build.h"
#include "verilatedos.h"

#include <cstddef>
#include <unordered_map>
#include <utility>
#include <vector>

//######################################################################
// What a walk over statements knows of each key, such as a variable, at the current point
//
// A walk that follows each branch of a statement needs the state from before it again for the next
// branch, and the joined state of all branches after it. This keeps the changes instead of copies,
// so that a branch costs what it changes, and not what there is:
//
//   Flow::Meeting meeting = flow.start();
//   for (each branch) {
//       ...                                 // Follow it, with calls of change()
//       flow.meet(meeting, join);           // If it gets to what follows
//       flow.rewind(meeting);
//   }
//   flow.finish(std::move(meeting), join);
//
// Meetings nest. A jump may meet at an outer one than the last.
//
// T_Value{} is what is known of a key that nothing was told about.

template <typename T_Key, typename T_Value>
class VhdlFlow final {
    // TYPES
    struct Entry final {
        T_Value value;
        std::size_t logged;  // One past the index of the last entry of m_log for this key
    };
    struct Change final {
        T_Key key;
        Entry before;
    };
    struct Joined final {
        T_Key key;
        T_Value value;
        std::size_t paths;  // How many of the paths changed it
    };

public:
    //! The paths to one point
    class Meeting final {
        friend class VhdlFlow;
        std::size_t m_mark;  // Size of m_log at the start of the statement
        std::size_t m_outer;  // The same of the meeting around this one
        std::size_t m_paths = 0;  // How many get there
        std::vector<Joined> m_joined;  // What any of them changed
        std::unordered_map<T_Key, std::size_t> m_indexes;  // Into m_joined

    public:
        bool reached() const { return m_paths != 0; }
    };

private:
    // STATE
    std::unordered_map<T_Key, Entry> m_entries;
    std::vector<Change> m_log;  // Changes of the current path
    std::size_t m_mark = 0;  // Size of m_log at the start of the innermost statement

public:
    // METHODS
    const T_Value& operator[](const T_Key& key) const {
        static const T_Value s_none{};
        const auto it = m_entries.find(key);
        return it == m_entries.end() ? s_none : it->second.value;
    }
    bool has(const T_Key& key) const { return m_entries.count(key) != 0; }
    //! The value of a key, which the caller changes before the next call
    T_Value& change(const T_Key& key) {
        Entry& entry = m_entries.emplace(key, Entry{T_Value{}, 0}).first->second;
        if (entry.logged <= m_mark) {
            m_log.push_back({key, entry});
            entry.logged = m_log.size();
        }
        return entry.value;
    }
    template <typename T_Callable>
    void foreach(T_Callable f) const {
        for (const auto& entry : m_entries) f(entry.first, entry.second.value);
    }
    Meeting start() {
        Meeting result;
        result.m_outer = m_mark;
        result.m_mark = m_mark = m_log.size();
        return result;
    }
    //! Call a function with each key that changed since a meeting started, its value from then,
    //! and that of now
    template <typename T_Callable>
    void foreachChange(const Meeting& meeting, T_Callable f) const {
        for (std::size_t i = meeting.m_mark; i < m_log.size(); ++i) {
            const Change& change = m_log[i];
            // Later changes of the same key have one of these as the one before
            if (change.before.logged > meeting.m_mark) continue;
            f(change.key, change.before.value, m_entries.at(change.key).value);
        }
    }
    //! The current path gets to the meeting. Calls `join` with the key, the value that earlier
    //! paths agreed on, which it changes, the value on this one, and whether there were none.
    template <typename T_Callable>
    void meet(Meeting& meeting, T_Callable join) const {
        ++meeting.m_paths;
        foreachChange(meeting, [&](const T_Key& key, const T_Value&, const T_Value& value) {
            const auto pair = meeting.m_indexes.emplace(key, meeting.m_joined.size());
            if (pair.second) meeting.m_joined.push_back({key, T_Value{}, 0});
            Joined& joined = meeting.m_joined[pair.first->second];
            join(key, joined.value, value, !joined.paths);
            ++joined.paths;
        });
    }
    //! Go back to the start of the statement
    void rewind(const Meeting& meeting) {
        for (; m_log.size() > meeting.m_mark; m_log.pop_back()) {
            Change& change = m_log.back();
            m_entries.at(change.key) = std::move(change.before);
        }
    }
    //! Continue at the start of the statement, as if it was not there
    void cancel(const Meeting& meeting) {
        rewind(meeting);
        m_mark = meeting.m_outer;
    }
    //! Continue where the paths meet, or at the start of the statement if there are none. Calls
    //! `join` for what some paths left as it was.
    template <typename T_Callable>
    void finish(Meeting meeting, T_Callable join) {
        cancel(meeting);
        for (Joined& joined : meeting.m_joined) {
            T_Value& value = change(joined.key);
            if (joined.paths < meeting.m_paths) join(joined.key, joined.value, value, false);
            value = std::move(joined.value);
        }
    }
};

#endif  // Guard
