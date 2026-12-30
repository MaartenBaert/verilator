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
//      same edge, also through logic without a clock. The value may depend on their order.
//
// This runs just before V3Active, when functions are inlined, constant conditions are gone, and
// ports and other plain copies are one variable with what they are connected to.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3LintRace.h"

#include "V3Cfg.h"
#include "V3StaticPrefix.h"

#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################

class LintRace final {
    // TYPES
    using Grains = VIntervalSet<uint64_t>;
    struct Read final {
        AstVarScope* m_vscp;  // The variable
        Grains m_grains;  // What is read of it
        const AstVarRef* m_refp;  // The first read
    };
    struct Block final {
        AstNodeProcedure* const m_nodep;  // The block
        bool m_comb = false;  // Without a clock, or at least without an edge in its list
        AstVarScope* m_clockp = nullptr;  // The clock, if it has one
        int m_edge = 0;  // Edge of the clock, plus 16 times its bit in m_clockp
        // Variables of the source that it writes. Without any, it only prints or is made by
        // Verilator, e.g. for an assertion.
        std::vector<AstVarScope*> m_writeps;
        bool m_readsDone = false;  // m_reads is set
        std::vector<Read> m_reads;  // See reads()
        explicit Block(AstNodeProcedure* nodep)
            : m_nodep{nodep} {}
    };

    // A block that reads something at a clock edge, and the read, or nullptr for any of its reads
    using Sampler = std::pair<const Block*, const AstVarRef*>;
    // By block without a clock: up to two that sample its result, also through other logic. One
    // could be the block that writes, and does not count.
    using Samplers = std::unordered_map<const Block*, std::vector<Sampler>>;

    // STATE
    std::vector<std::unique_ptr<Block>> m_blockps;  // All blocks
    std::unordered_map<const AstVarScope*, std::vector<Block*>> m_readers;  // Blocks that read it
    // Blocks that write it, other than only at the start
    std::unordered_map<const AstVarScope*, std::vector<Block*>> m_writers;
    std::map<std::pair<const AstVarScope*, int>, Samplers> m_samplers;  // By clock and edge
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

public:
    // Whether the block is Verilog, and not for a test bench
    static bool isLogic(const AstNode* nodep) {
        return isVerilog(nodep) && !isTestbench(nodep) && !nodep->exists([](const AstNode* nodep) {
            return VN_IS(nodep, Finish) || VN_IS(nodep, Stop);
        });
    }

private:
    // What the block reads before it assigns it, other than to print it
    static const std::vector<Read>& reads(Block& block) {
        if (block.m_readsDone) return block.m_reads;
        block.m_readsDone = true;
        if (isTestbench(block.m_nodep)) return block.m_reads;
        std::unordered_set<const AstVarRef*> printed;
        block.m_nodep->foreach([&](const AstDisplay* displayp) {
            displayp->foreach([&](const AstVarRef* refp) { printed.insert(refp); });
        });
        std::unordered_map<const AstVarScope*, const AstVarRef*> refps;
        block.m_nodep->foreach([&](const AstVarRef* refp) {
            if (refp->access().isReadOrRW() && !printed.count(refp)) {
                refps.emplace(refp->varScopep(), refp);
            }
        });
        for (auto& pair : V3Cfg::liveVarScopes(*CfgGraph::build(block.m_nodep->stmtsp()))) {
            const auto it = refps.find(pair.first);
            if (it == refps.end()) continue;
            block.m_reads.push_back({pair.first, pair.second, it->second});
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
            const AstSel* const selp = VN_CAST(itemp->sensp(), Sel);
            const AstVarRef* const refp = VN_CAST(selp ? selp->fromp() : itemp->sensp(), VarRef);
            if (itemp->edgeType() != VEdgeType::ET_CHANGED) block.m_comb = false;
            if (!itemp->edgeType().anEdge() || !refp) continue;
            if (selp && !VN_IS(selp->lsbp(), Const)) continue;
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
            block.m_edge = itemp->edgeType() + 16 * (selp ? selp->lsbConst() : 0);
        }
    }

    void collect(AstScope* scopep) {
        for (AstNode* const nodep : scopep->blockspList()) {
            AstNodeProcedure* const procp = VN_CAST(nodep, NodeProcedure);
            if (!procp || !procp->stmtsp()) continue;
            m_blockps.emplace_back(new Block{procp});
            Block* const blockp = m_blockps.back().get();
            findClock(*blockp);
            const bool later
                = VN_IS(procp, Always) || isTestbench(procp);  // Not only at the start
            procp->stmtsp()->foreachAndNext([&](const AstVarRef* refp) {
                AstVarScope* const vscp = refp->varScopep();
                const auto add = [&](std::vector<Block*>& blockps) {
                    if (!blockps.empty() && blockps.back() == blockp) return false;
                    blockps.push_back(blockp);
                    return true;
                };
                if (refp->access().isReadOrRW()) add(m_readers[vscp]);
                if (later && refp->access().isWriteOrRW() && add(m_writers[vscp])
                    && !isInternal(vscp)) {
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
            if (blockp != exceptp) return true;
        }
        return false;
    }

    // SENSMISSING
    void checkList(Block& block) {
        AstAlways* const alwaysp = VN_CAST(block.m_nodep, Always);
        if (!block.m_comb || !alwaysp->sentreep() || block.m_writeps.empty()) return;
        if (!isLogic(alwaysp)) return;
        // Written with '<=', so it reads the old value, unless it counts events
        std::unordered_set<const AstVarScope*> laterps;
        alwaysp->foreach([&](const AstAssignDly* nodep) {
            nodep->lhsp()->foreach([&](const AstVarRef* refp) {
                const bool counts = nodep->rhsp()->exists(
                    [&](const AstVarRef* rp) { return rp->varScopep() == refp->varScopep(); });
                if (refp->access().isWriteOrRW() && !counts) laterps.insert(refp->varScopep());
            });
        });
        const V3StaticPrefix list{alwaysp->sentreep()};
        const V3StaticPrefix body{alwaysp};
        const auto& listRefs = list.varRefs();
        const auto& bodyRefs = body.varRefs();
        string names;
        const AstVarRef* firstp = nullptr;
        for (const Read& read : reads(block)) {
            AstVarScope* const vscp = read.m_vscp;
            Grains missing = read.m_grains;
            const auto listIt = listRefs.find(vscp);
            if (listIt != listRefs.end()) missing = missing.minus(listIt->second.m_mayRd);
            if (!laterps.count(vscp)) {
                if (!mayChange(vscp, &block)) continue;
                const auto bodyIt = bodyRefs.find(vscp);
                if (bodyIt != bodyRefs.end()) missing = missing.minus(bodyIt->second.m_mayWr);
            }
            if (missing.empty()) continue;
            if (!firstp) firstp = read.m_refp;
            names += (names.empty() ? "" : ", ") + vscp->varp()->prettyNameQ();
        }
        if (!firstp || !m_reported.insert(alwaysp->fileline()).second) return;
        alwaysp->v3warn(SENSMISSING,
                        "Block reads signals that are missing from its sensitivity list: "
                            << names << '\n'
                            << alwaysp->warnMore()
                            << "... Synthesis updates the result when they change, but simulation"
                               " does not\n"
                            << alwaysp->warnMore() << "... Suggest 'always_comb' or 'always @*'\n"
                            << alwaysp->warnContextPrimary() << '\n'
                            << firstp->warnOther() << "... Location of read\n"
                            << firstp->warnContextSecondary());
    }

    // The block without a clock that makes all of what is read and nothing else, or nullptr. What
    // other blocks make may not depend on everything that they read.
    Block* madeBy(const Read& read) {
        const std::vector<Block*>& writerps = m_writers[read.m_vscp];
        if (writerps.size() != 1 || !writerps[0]->m_comb) return nullptr;
        const Grains all{0, read.m_vscp->dtypep()->grains()};
        if (!all.minus(read.m_grains).empty()) return nullptr;
        for (const AstVarScope* const vscp : writerps[0]->m_writeps) {
            if (vscp == read.m_vscp) continue;
            const std::vector<Block*>& readerps = m_readers[vscp];
            const bool temporary = readerps.size() == 1 && readerps[0] == writerps[0];
            if (!temporary || vscp->varp()->isPrimaryIO()) return nullptr;
        }
        return writerps[0];
    }

    // Go back from everything that is read at the edge of the block
    Samplers& samplers(const Block& block) {
        const auto pair
            = m_samplers.emplace(std::make_pair(block.m_clockp, block.m_edge), Samplers{});
        Samplers& samplers = pair.first->second;
        if (!pair.second) return samplers;
        std::vector<std::pair<Block*, Sampler>> todos;  // Blocks with reads to follow
        for (const auto& blockp : m_blockps) {
            if (blockp->m_comb || blockp->m_writeps.empty()) continue;
            if (blockp->m_clockp != block.m_clockp || blockp->m_edge != block.m_edge) continue;
            todos.push_back({blockp.get(), {blockp.get(), nullptr}});
        }
        while (!todos.empty()) {
            const auto todo = todos.back();
            todos.pop_back();
            for (const Read& read : reads(*todo.first)) {
                Block* const makerp = madeBy(read);
                if (!makerp) continue;
                std::vector<Sampler>& found = samplers[makerp];
                if (found.size() == 2) continue;
                if (!found.empty() && found[0].first == todo.second.first) continue;
                found.push_back(todo.second);
                if (!found.back().second) found.back().second = read.m_refp;
                todos.push_back({makerp, found.back()});
            }
        }
        return samplers;
    }

    // Another block's read of the variable at the edge that the block writes it, or nullptr
    const AstVarRef* findRace(const Block& block, AstVarScope* vscp, const Grains& written) {
        Samplers* samplersp = nullptr;
        for (Block* const readerp : m_readers[vscp]) {
            if (readerp == &block || readerp->m_writeps.empty()) continue;
            const AstVarRef* sampledp = nullptr;
            if (readerp->m_comb) {
                if (!samplersp) samplersp = &samplers(block);
                for (const Sampler& sampler : (*samplersp)[readerp]) {
                    if (sampler.first != &block) sampledp = sampler.second;
                }
                if (!sampledp) continue;
            } else if (readerp->m_clockp != block.m_clockp || readerp->m_edge != block.m_edge) {
                continue;
            }
            for (const Read& read : reads(*readerp)) {
                if (read.m_vscp != vscp || common(read.m_grains, written).empty()) continue;
                return sampledp ? sampledp : read.m_refp;
            }
        }
        return nullptr;
    }

    // BLKSEQRACE
    void checkBlocking(const Block& block) {
        if (!block.m_clockp || block.m_writeps.empty() || isTestbench(block.m_nodep)) return;
        std::unordered_set<const AstVarScope*> doneps;  // Variables with a message
        block.m_nodep->foreach([&](AstNodeAssign* nodep) {
            if (VN_IS(nodep, AssignDly)) return;
            const V3StaticPrefix target{nodep->lhsp()};
            const auto& targetRefs = target.varRefs();
            nodep->lhsp()->foreach([&](const AstVarRef* refp) {
                AstVarScope* const vscp = refp->varScopep();
                if (!refp->access().isWriteOrRW() || isInternal(vscp)) return;
                if (doneps.count(vscp)) return;
                if (vscp->varp()->fileline()->warnIsOff(V3ErrorCode::BLKSEQRACE)) return;
                const auto it = targetRefs.find(vscp);
                if (it == targetRefs.end()) return;  // Out of range
                const bool known = m_reported.count(refp->fileline());
                const AstVarRef* const readp
                    = known ? nullptr : findRace(block, vscp, it->second.m_mayWr);
                if (known || readp) doneps.insert(vscp);
                if (!readp) return;
                m_reported.insert(refp->fileline());
                refp->v3warn(BLKSEQRACE,
                             "Variable written with '=' in a sequential block is read by another"
                             " block on the same clock edge: "
                                 << vscp->varp()->prettyNameQ() << '\n'
                                 << refp->warnMore()
                                 << "... The value read may depend on the order of the blocks\n"
                                 << refp->warnMore()
                                 << "... Suggest using delayed assignment '<='\n"
                                 << refp->warnContextPrimary() << '\n'
                                 << readp->warnOther() << "... Location of read\n"
                                 << readp->warnContextSecondary());
            });
        });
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

bool V3LintRace::isLogic(const AstNode* nodep) { return LintRace::isLogic(nodep); }

void V3LintRace::lintAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    LintRace{nodep};
}
