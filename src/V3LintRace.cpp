// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Lint checks for code that tools simulate differently
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
// V3LintRace's Checks. None of them changes the tree:
//
// SENSMISSING:
//      An 'always @(list)' without edges reads a signal that its list does not have. Synthesis
//      makes combinational logic of it, but simulation waits for the signals in the list.
//
// BLKSEQRACE:
//      A block writes a variable with '=' at a clock edge, and another block reads it at the
//      same edge, also through logic without a clock. The value depends on their order.
//
// This runs just before V3Active, when functions are inlined, constant conditions are gone, and
// ports and other plain copies are one variable with what they are connected to.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3LintRace.h"

#include "V3Cfg.h"
#include "V3StaticPrefix.h"

#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################

class LintRace final {
    // TYPES
    using Grains = VIntervalSet<uint64_t>;
    using VarGrains = std::unordered_map<AstVarScope*, Grains>;
    struct Block final {
        AstNodeProcedure* const m_nodep;  // The block
        bool m_comb = false;  // Without a clock, or at least without an edge in its list
        AstVarScope* m_clockp = nullptr;  // The clock, if it has one
        VEdgeType m_edge = VEdgeType::ET_CHANGED;  // Edge of the clock
        // Variables of the source that it writes. Without any, it only prints or is made by
        // Verilator, e.g. for an assertion.
        std::vector<AstVarScope*> m_writeps;
        bool m_readsDone = false;  // m_reads is set
        // What it reads before it assigns it
        std::vector<std::pair<AstVarScope*, Grains>> m_reads;
        explicit Block(AstNodeProcedure* nodep)
            : m_nodep{nodep} {}
    };

    // STATE
    std::vector<std::unique_ptr<Block>> m_blockps;  // All blocks
    std::unordered_map<const AstVarScope*, std::vector<Block*>> m_readers;  // Blocks that read it
    std::unordered_map<const AstVarScope*, std::vector<Block*>> m_writers;  // Blocks that write it
    std::set<const FileLine*> m_reported;  // To report once what is in several instances

    // METHODS
    static Grains common(const Grains& a, const Grains& b) { return a.minus(a.minus(b)); }

    // Variables that Verilator adds
    static bool isInternal(const AstVarScope* vscp) {
        const string name = vscp->varp()->origName();
        return VString::startsWith(name, "__V") || VString::startsWith(name, "_Vpast_");
    }

    // The VHDL frontend has its own checks
    static bool isVerilog(const AstNode* nodep) {
        return v3Global.opt.fileSourceLang(nodep->fileline()->filename()) != V3SourceLang::VHDL;
    }

    // Whether the block waits, or has statements for test benches only
    static bool isTestbench(const AstNode* nodep) {
        return nodep->exists([](const AstNode* nodep) {
            return nodep->isTimingControl() || VN_IS(nodep, Fork) || VN_IS(nodep, FireEvent)
                   || VN_IS(nodep, AssignForce) || VN_IS(nodep, Release)
                   || VN_IS(nodep, AssignCont) || VN_IS(nodep, Deassign);
        });
    }

    // The first read of the variable other than to print it
    static const AstVarRef* findRead(const AstNode* nodep, const AstVarScope* vscp) {
        std::unordered_set<const AstVarRef*> printed;
        nodep->foreach([&](const AstDisplay* displayp) {
            displayp->foreach([&](const AstVarRef* refp) { printed.insert(refp); });
        });
        const AstVarRef* foundp = nullptr;
        nodep->foreach([&](const AstVarRef* refp) {
            if (foundp || refp->varScopep() != vscp || !refp->access().isReadOrRW()) return;
            if (!printed.count(refp)) foundp = refp;
        });
        return foundp;
    }

    // What the block reads before it assigns it
    static const std::vector<std::pair<AstVarScope*, Grains>>& reads(Block& block) {
        if (!block.m_readsDone) {
            block.m_readsDone = true;
            if (!isTestbench(block.m_nodep)) {
                block.m_reads = V3Cfg::liveVarScopes(*CfgGraph::build(block.m_nodep->stmtsp()));
            }
        }
        return block.m_reads;
    }

    // The edge that is the clock is the only one, or the only one that the block does not read
    static void findClock(Block& block) {
        const AstAlways* const alwaysp = VN_CAST(block.m_nodep, Always);
        if (!alwaysp) return;
        block.m_comb = alwaysp->sentreep() || alwaysp->keyword() != VAlwaysKwd::ALWAYS;
        if (!alwaysp->sentreep()) return;
        const AstSenItem* const firstp = alwaysp->sentreep()->sensesp();
        for (const AstSenItem* itemp = firstp; itemp; itemp = VN_AS(itemp->nextp(), SenItem)) {
            const AstVarRef* const refp = VN_CAST(itemp->sensp(), VarRef);
            if (itemp->edgeType() != VEdgeType::ET_CHANGED) block.m_comb = false;
            if (!itemp->edgeType().anEdge() || !refp) continue;
            if (firstp->nextp() && alwaysp->stmtsp()->existsAndNext([&](const AstVarRef* readp) {
                    return readp->varScopep() == refp->varScopep();
                })) {
                continue;
            }
            // Several clocks
            if (block.m_clockp) {
                block.m_clockp = nullptr;
                return;
            }
            block.m_clockp = refp->varScopep();
            block.m_edge = itemp->edgeType();
        }
    }

    void collect(AstScope* scopep) {
        for (AstNode* const nodep : scopep->blockspList()) {
            AstNodeProcedure* const procp = VN_CAST(nodep, NodeProcedure);
            if (!procp || !procp->stmtsp()) continue;
            m_blockps.emplace_back(new Block{procp});
            Block* const blockp = m_blockps.back().get();
            findClock(*blockp);
            procp->stmtsp()->foreachAndNext([&](const AstVarRef* refp) {
                AstVarScope* const vscp = refp->varScopep();
                const auto add = [&](std::vector<Block*>& blockps) {
                    if (!blockps.empty() && blockps.back() == blockp) return false;
                    blockps.push_back(blockp);
                    return true;
                };
                if (refp->access().isReadOrRW()) add(m_readers[vscp]);
                if (refp->access().isWriteOrRW() && add(m_writers[vscp]) && !isInternal(vscp)) {
                    blockp->m_writeps.push_back(vscp);
                }
            });
        }
    }

    // Whether something other than the block may change the variable after the start
    bool mayChange(const AstVarScope* vscp, const Block* exceptp) const {
        const AstVar* const varp = vscp->varp();
        if (varp->valuep() || varp->isXTemp()) return false;
        if ((varp->isPrimaryIO() && varp->isNonOutput()) || varp->isSigUserRWPublic()) return true;
        const auto it = m_writers.find(vscp);
        if (it == m_writers.end()) return false;
        for (const Block* const blockp : it->second) {
            if (blockp == exceptp) continue;
            if (VN_IS(blockp->m_nodep, Always) || isTestbench(blockp->m_nodep)) return true;
        }
        return false;
    }

    // SENSMISSING
    void checkList(Block& block) {
        AstAlways* const alwaysp = VN_CAST(block.m_nodep, Always);
        if (!block.m_comb || !alwaysp->sentreep() || block.m_writeps.empty()) return;
        if (alwaysp->exists(
                [](const AstNode* nodep) { return VN_IS(nodep, Finish) || VN_IS(nodep, Stop); })) {
            return;
        }
        const V3StaticPrefix list{alwaysp->sentreep()};
        const V3StaticPrefix body{alwaysp};
        const auto& listRefs = list.varRefs();
        const auto& bodyRefs = body.varRefs();
        string names;
        const AstVarRef* firstp = nullptr;
        for (const auto& pair : reads(block)) {
            AstVarScope* const vscp = pair.first;
            Grains missing = pair.second;
            const auto listIt = listRefs.find(vscp);
            if (listIt != listRefs.end()) missing = missing.minus(listIt->second.m_mayRd);
            const auto bodyIt = bodyRefs.find(vscp);
            if (bodyIt != bodyRefs.end()) missing = missing.minus(bodyIt->second.m_mayWr);
            if (missing.empty() || !mayChange(vscp, &block)) continue;
            const AstVarRef* const refp = findRead(alwaysp, vscp);
            if (!refp) continue;
            if (!firstp) firstp = refp;
            names += (names.empty() ? "" : ", ") + vscp->varp()->prettyNameQ();
        }
        if (!firstp || !m_reported.insert(alwaysp->fileline()).second) return;
        alwaysp->v3warn(SENSMISSING,
                        "Block reads signals that are missing from its sensitivity list: "
                            << names << '\n'
                            << alwaysp->warnMore()
                            << "... Synthesis updates the result when they change, but simulation"
                               " does not\n"
                            << alwaysp->warnMore() << "... Suggest 'always @*'\n"
                            << alwaysp->warnContextPrimary() << '\n'
                            << firstp->warnOther() << "... Location of read\n"
                            << firstp->warnContextSecondary());
    }

    // A read of the variable at the edge that the block writes it, or nullptr
    const AstVarRef* findRace(const Block& block, AstVarScope* writtenp, const Grains& written) {
        std::unordered_set<const AstVarScope*> doneps{writtenp};
        std::vector<AstVarScope*> todops{writtenp};
        while (!todops.empty()) {
            AstVarScope* const vscp = todops.back();
            todops.pop_back();
            for (Block* const readerp : m_readers[vscp]) {
                if (readerp == &block || readerp->m_writeps.empty()) continue;
                if (!readerp->m_comb
                    && (readerp->m_clockp != block.m_clockp || readerp->m_edge != block.m_edge)) {
                    continue;
                }
                for (const auto& pair : reads(*readerp)) {
                    if (pair.first != vscp) continue;
                    if (vscp == writtenp && common(pair.second, written).empty()) continue;
                    const AstVarRef* const refp = findRead(readerp->m_nodep, vscp);
                    if (!refp) continue;
                    if (!readerp->m_comb) return refp;
                    for (AstVarScope* const nextp : readerp->m_writeps) {
                        if (doneps.insert(nextp).second) todops.push_back(nextp);
                    }
                }
            }
        }
        return nullptr;
    }

    // BLKSEQRACE
    void checkBlocking(const Block& block) {
        if (!block.m_clockp || block.m_writeps.empty()) return;
        VarGrains written;
        std::vector<const AstVarRef*> refps;  // First write of each variable
        block.m_nodep->foreach([&](AstNodeAssign* nodep) {
            if (VN_IS(nodep, AssignDly)) return;
            const V3StaticPrefix target{nodep->lhsp()};
            const auto& targetRefs = target.varRefs();
            nodep->lhsp()->foreach([&](const AstVarRef* refp) {
                if (!refp->access().isWriteOrRW()) return;
                AstVarScope* const vscp = refp->varScopep();
                const auto it = targetRefs.find(vscp);
                if (it == targetRefs.end()) return;  // Out of range
                if (!written.count(vscp)) refps.push_back(refp);
                written[vscp].add(it->second.m_mayWr);
            });
        });
        for (const AstVarRef* const refp : refps) {
            AstVarScope* const vscp = refp->varScopep();
            if (isInternal(vscp)) continue;
            if (vscp->varp()->fileline()->warnIsOff(V3ErrorCode::BLKSEQRACE)) continue;
            const AstVarRef* const readp = findRace(block, vscp, written.at(vscp));
            if (!readp || !m_reported.insert(refp->fileline()).second) continue;
            refp->v3warn(BLKSEQRACE,
                         "Variable written with '=' in a sequential block is read by another block"
                         " on the same clock edge: "
                             << vscp->varp()->prettyNameQ() << '\n'
                             << refp->warnMore()
                             << "... The value read depends on the order of the blocks\n"
                             << refp->warnMore() << "... Suggest using delayed assignment '<='\n"
                             << refp->warnContextPrimary() << '\n'
                             << readp->warnOther() << "... Location of read\n"
                             << readp->warnContextSecondary());
        }
    }

public:
    // CONSTRUCTORS
    explicit LintRace(AstNetlist* netlistp) {
        collect(netlistp->topScopep()->scopep());
        for (AstNodeModule* const modp : netlistp->modulespList()) {
            for (AstNode* const nodep : modp->stmtspList()) {
                if (AstScope* const scopep = VN_CAST(nodep, Scope)) collect(scopep);
            }
        }
        for (const auto& blockp : m_blockps) {
            if (!isVerilog(blockp->m_nodep)) continue;
            const FileLine* const flp = blockp->m_nodep->fileline();
            if (!flp->warnIsOff(V3ErrorCode::SENSMISSING)) checkList(*blockp);
            if (!flp->warnIsOff(V3ErrorCode::BLKSEQRACE)) checkBlocking(*blockp);
        }
    }
};

//######################################################################
// V3LintRace class functions

void V3LintRace::lintAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    LintRace{nodep};
}
