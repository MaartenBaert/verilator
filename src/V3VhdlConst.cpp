// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Large constants of VHDL in the generated C++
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

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlConst.h"

#include "V3Ast.h"
#include "V3ConstPool.h"
#include "V3Stats.h"

#include <set>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace {

constexpr int MIN_WORDS = 64;  // A smaller constant is written as in Verilog
constexpr int MIN_REPEATS = 32;  // Of the element in all of the constant
constexpr int MAX_ELEMENT = 1024;  // Width of the largest element that is looked for

std::set<std::string> s_filenames;  // Files with VHDL

using Words = std::vector<uint32_t>;

//! The 32 bits from `lsb`. Those beyond the end are zero.
uint32_t wordAt(const Words& words, int64_t lsb) {
    const size_t index = static_cast<size_t>(lsb / VL_EDATASIZE);
    const int shift = static_cast<int>(lsb % VL_EDATASIZE);
    const uint64_t low = index < words.size() ? words[index] : 0;
    const uint64_t high = index + 1 < words.size() ? words[index + 1] : 0;
    return static_cast<uint32_t>((low | (high << 32U)) >> shift);
}

//! A large constant, as one element that fills all of it, and a part that is different
class FilledConst final {
    const V3Number& m_num;  // Value of the constant
    const int m_width;  // Of the constant. V3Clean has rounded up that of its node.
    Words m_words;  // The constant
    int m_elementWidth = 0;  // Width of the element
    Words m_element;  // The lowest bits of the constant that the element would give
    int m_first = 0;  // The first word that is different
    int m_end = 0;  // The word after the last one that is different

    uint32_t filled(int word) const {
        return wordAt(m_element, static_cast<int64_t>(word) * VL_EDATASIZE % m_elementWidth);
    }
    uint32_t mask(int word) const {  // The bits that a word has
        return word + 1 == size() ? VL_MASK_E(m_width) : ~0U;
    }
    bool isFilled(int word) const { return !((m_words[word] ^ filled(word)) & mask(word)); }

    //! The width of the element that the bits from `lsb` up to `end` repeat, or 0
    int findElement(int lsb, int end) const {
        for (int width = 1; width <= MAX_ELEMENT && width <= m_width / MIN_REPEATS; ++width) {
            if (m_width % width) continue;
            bool repeats = true;
            for (int64_t bit = lsb; repeats && bit + width + VL_EDATASIZE <= end;
                 bit += VL_EDATASIZE) {
                repeats = wordAt(m_words, bit) == wordAt(m_words, bit + width);
            }
            if (repeats) return width;
        }
        return 0;
    }

    //! Take the element that the bits from `lsb` up to `end` repeat. Whether it gives most of the
    //! constant.
    bool fill(int lsb, int end) {
        m_elementWidth = findElement(lsb, end);
        if (!m_elementWidth) return false;
        // A larger one that is not wider than a word takes fewer steps
        while (m_elementWidth * 2 <= VL_EDATASIZE && m_width % (m_elementWidth * 2) == 0) {
            m_elementWidth *= 2;
        }
        // So many bits that there are 32 from each bit of the element
        const int64_t start
            = (static_cast<int64_t>(lsb) + m_elementWidth - 1) / m_elementWidth * m_elementWidth;
        m_element.clear();
        for (int bit = 0; bit < m_elementWidth + VL_EDATASIZE; bit += VL_EDATASIZE) {
            m_element.push_back(wordAt(m_words, start + bit));
        }
        m_element.push_back(wordAt(m_words, start + m_element.size() * VL_EDATASIZE));
        m_first = 0;
        m_end = size();
        while (m_first < m_end && isFilled(m_first)) ++m_first;
        while (m_first < m_end && isFilled(m_end - 1)) --m_end;
        // The part that is different is a wide constant too
        if (m_first < m_end) {
            m_end = std::max(m_end, VL_WQ_WORDS_E + 1);
            m_first = std::min(m_first, m_end - VL_WQ_WORDS_E - 1);
        }
        return m_end - m_first <= size() / 2;
    }

    std::string elementWord(int word) const {
        const int left = m_elementWidth - word * VL_EDATASIZE;
        std::ostringstream os;
        os << "0x" << std::hex << (m_element[word] & (left < VL_EDATASIZE ? VL_MASK_E(left) : ~0U))
           << "U";
        return os.str();
    }

public:
    explicit FilledConst(const AstConst* constp)
        : m_num{constp->num()}
        , m_width{m_num.width()} {
        m_words.reserve(constp->widthWords());
        for (int i = 0; i < constp->widthWords(); ++i) m_words.push_back(m_num.edataWord(i));
    }

    int size() const { return static_cast<int>(m_words.size()); }

    //! Whether writing it that way is shorter. An array that is loaded from one end has the
    //! element at the other one.
    bool find() {
        const int part = size() / 4 * VL_EDATASIZE;
        return fill(0, part) || fill(m_width - part, m_width);
    }

    bool isZeroFilled() const {
        return std::all_of(m_element.begin(), m_element.end(), [](uint32_t w) { return !w; });
    }

    //! The statement that gives a variable this value
    AstCStmt* newStmt(FileLine* flp, AstVarRef* refp) const {
        AstCStmt* const stmtp = new AstCStmt{flp};
        const int valueWords = VL_WORDS_I(m_elementWidth);
        if (isZeroFilled()) {
            stmtp->add("VL_ZERO_W(" + std::to_string(m_width) + ", ");
            stmtp->add(refp->cloneTree(false));
            stmtp->add(");\n");
        } else {
            std::string letter;
            std::string value;
            if (m_elementWidth <= VL_EDATASIZE) {
                letter = "I";
                value = elementWord(0);
            } else if (m_elementWidth <= VL_QUADSIZE) {
                letter = "Q";
                value = "((static_cast<QData>(" + elementWord(1) + ") << 32U) | " + elementWord(0)
                        + ")";
            } else {
                letter = "W";
                for (int i = 0; i < valueWords; ++i) value += (i ? ", " : "") + elementWord(i);
                value = "VlWide<" + std::to_string(valueWords) + ">{{" + value + "}}";
            }
            stmtp->add("VL_REPLICATE_W" + letter + "I(" + std::to_string(m_elementWidth) + ", ");
            stmtp->add(refp->cloneTree(false));
            stmtp->add(", " + value + ", " + std::to_string(m_width / m_elementWidth) + "U);\n");
        }
        if (m_first < m_end) {
            const int lsb = m_first * VL_EDATASIZE;
            const int msb = std::min(m_end * VL_EDATASIZE, m_width) - 1;
            V3Number num{flp, msb - lsb + 1, 0};
            num.opSel(m_num, msb, lsb);
            AstConst* const partp = new AstConst{flp, num};
            stmtp->add("VL_ASSIGN_W(" + std::to_string(num.width()) + ", WDataOutP{");
            stmtp->add(refp->cloneTree(false));
            stmtp->add("} + " + std::to_string(m_first) + ", ");
            stmtp->add(V3ConstPool::find(partp));
            stmtp->add(");\n");
            VL_DO_DANGLING(partp->deleteTree(), partp);
        }
        return stmtp;
    }
};

}  // namespace

void V3VhdlConst::addFile(const std::string& filename) { s_filenames.insert(filename); }

void V3VhdlConst::fillAll(AstNetlist* rootp) {
    if (s_filenames.empty()) return;
    std::vector<std::pair<AstNodeAssign*, bool>> assignps;  // And whether it runs only once
    const auto addAssign = [&](AstNodeAssign* assignp, bool once) {
        const AstConst* const constp = VN_CAST(assignp->rhsp(), Const);
        const AstVarRef* const refp = VN_CAST(assignp->lhsp(), VarRef);
        if (!constp || !refp || constp->widthWords() < MIN_WORDS || !constp->num().isNumber()
            || constp->num().isFourState() || !s_filenames.count(constp->fileline()->filename())) {
            return;
        }
        // The emitter writes an assignment of a SystemC variable in another form
        if (AstVar::scVarRecurse(assignp->lhsp())) return;
        const AstNodeDType* const dtypep = refp->dtypep()->skipRefp();
        if (dtypep->isIntegralOrPacked() && dtypep->width() == constp->width()) {
            assignps.emplace_back(assignp, once);
        }
    };
    rootp->foreach([&](AstCFunc* funcp) {
        funcp->foreach([&](AstNodeAssign* assignp) { addAssign(assignp, funcp->slow()); });
    });
    VDouble0 statFilled;
    for (const auto& pair : assignps) {
        AstNodeAssign* const assignp = pair.first;
        FilledConst value{VN_AS(assignp->rhsp(), Const)};
        if (!value.find()) continue;
        // To copy a constant is faster than to fill with anything but zero
        if (!pair.second && !value.isZeroFilled()) continue;
        assignp->replaceWith(value.newStmt(assignp->fileline(), VN_AS(assignp->lhsp(), VarRef)));
        VL_DO_DANGLING(assignp->deleteTree(), assignp);
        ++statFilled;
    }
    V3Stats::addStat("VHDL, Large values written as one element many times", statFilled);
    V3Global::dumpCheckGlobalTree("vhdlconst", 0, dumpTreeEitherLevel() >= 3);
}
