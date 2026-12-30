// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend driver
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
//
// VHDL frontend driver: collects design files, then runs the frontend
// (V3VhdlNative). VHDL design units are order independent, so files are only
// collected while the sources are read; the frontend parses and elaborates the
// whole library when finish() runs.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlParse.h"

#include "V3FileLine.h"
#include "V3Global.h"
#include "V3VhdlNative.h"

#include <set>
#include <string>
#include <vector>

namespace {

//! One VHDL source file handed to the frontend
struct VhdlFile final {
    std::string filename;  // Resolved path
    std::string libname;  // Library the file was requested in
    bool inLibrary = false;  // File came from a -v/--library file
};

}  // namespace

//######################################################################
// Implementation state: the frontend design library

class V3VhdlParseImp final {
public:
    AstNetlist* const m_rootp;  // Netlist to emit into
    std::vector<VhdlFile> m_files;  // Input design files

    explicit V3VhdlParseImp(AstNetlist* rootp)
        : m_rootp{rootp} {}
    ~V3VhdlParseImp() = default;

    //! Parse, elaborate and lower the collected files. Returns the modules it adds.
    std::set<AstNodeModule*> finish(VInFilter* filterp);
};

std::set<AstNodeModule*> V3VhdlParseImp::finish(VInFilter* filterp) {
    if (m_files.empty()) return {};
    std::vector<V3VhdlNativeFile> files;
    files.reserve(m_files.size());
    for (const VhdlFile& vfile : m_files) {
        files.push_back(V3VhdlNativeFile{vfile.filename, vfile.libname, vfile.inLibrary});
    }
    return V3VhdlNative::emit(m_rootp, files, filterp);
}

//######################################################################
// V3VhdlParse

V3VhdlParse::V3VhdlParse(AstNetlist* rootp)
    : m_impp{new V3VhdlParseImp{rootp}} {}

V3VhdlParse::~V3VhdlParse() { delete m_impp; }

void V3VhdlParse::parseFile(FileLine* fileline, const std::string& filename, bool inLibrary,
                            const std::string& libname, const std::string& errmsg) {
    if (v3Global.opt.preprocOnly()) {
        fileline->v3warn(E_UNSUPPORTED,
                         "Unsupported: VHDL with -E; VHDL has no preprocessor: " << filename);
        return;
    }
    const std::string resolved = v3Global.opt.filePath(fileline, filename, "", errmsg);
    if (resolved.empty()) return;  // filePath reported the error
    for (const VhdlFile& vfile : m_impp->m_files) {
        if (vfile.filename == resolved) return;  // Already collected
    }
    m_impp->m_files.push_back(VhdlFile{resolved, libname, inLibrary});
}

void V3VhdlParse::finish(VInFilter* filterp) { m_modules = m_impp->finish(filterp); }
