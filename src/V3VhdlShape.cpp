// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: The parts of records and arrays of VHDL
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2027-2027 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlShape.h"

#include <unordered_map>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace {

std::vector<std::unique_ptr<V3VhdlShape>> s_shapeps;  // All that variables have

//! The data type with these parts, and the same kind of bits as the vector had
AstNodeDType* newDType(FileLine* flp, const V3VhdlShape& shape, VBasicDTypeKwd kwd) {
    AstTypeTable* const tablep = v3Global.rootp()->typeTablep();
    AstNodeDType* const flatp
        = shape.width == 1 ? tablep->findLogicBitDType(flp, kwd, 1, 1, VSigning::UNSIGNED)
                           : tablep->findLogicBitDType(flp, kwd, VNumRange{shape.width - 1, 0},
                                                       shape.width, VSigning::UNSIGNED);
    if (!shape.hasParts()) return flatp;
    if (shape.elemp) {
        AstRange* const rangep = new AstRange{flp, VNumRange{shape.left, shape.right}};
        AstNodeDType* const arrayp
            = new AstPackArrayDType{flp, newDType(flp, *shape.elemp, kwd), rangep};
        tablep->addTypesp(arrayp);
        return arrayp;
    }
    AstStructDType* const structp = new AstStructDType{flp, VSigning::UNSIGNED};
    int lsb = shape.width;
    int index = 0;
    for (const auto& field : shape.fields) {
        AstMemberDType* const memberp
            = new AstMemberDType{flp, structp, index++, AstNode::encodeName(field.first),
                                 newDType(flp, *field.second, kwd)};
        memberp->dtypeFrom(memberp->subDTypep());
        lsb -= field.second->width;
        memberp->lsb(lsb);
        structp->addMembersp(memberp);
    }
    UASSERT_OBJ(lsb == 0, structp, "The fields of a record do not fill it");
    structp->name("vhdl_record_" + cvtToStr(structp->uniqueNum()));
    structp->widthForce(shape.width, shape.width);
    structp->dtypep(structp);
    structp->refDTypep(flatp);
    tablep->addTypesp(structp);
    return structp;
}

}  // namespace

const V3VhdlShape* V3VhdlShape::keep(std::unique_ptr<V3VhdlShape> shapep) {
    s_shapeps.push_back(std::move(shapep));
    return s_shapeps.back().get();
}

void V3VhdlShape::applyAll(AstNetlist* rootp) {
    UINFO(2, __FUNCTION__ << ":");
    if (s_shapeps.empty()) return;
    std::vector<AstVar*> varps;
    rootp->foreach([&](AstVar* varp) {
        if (varp->vhdlShapep()) varps.push_back(varp);
    });
    std::vector<AstVarScope*> vscps;
    rootp->foreach([&](AstVarScope* vscp) {
        if (vscp->varp()->vhdlShapep()) vscps.push_back(vscp);
    });
    std::unordered_map<const V3VhdlShape*, AstNodeDType*> dtypeps;
    for (AstVar* const varp : varps) {
        AstNodeDType*& dtypepr = dtypeps[varp->vhdlShapep()];
        if (!dtypepr) {
            FileLine* const flp = new FileLine{varp->fileline()};
            flp->modifyWarnOff(V3ErrorCode::ASCRANGE, true);
            dtypepr = newDType(flp, *varp->vhdlShapep(), varp->dtypep()->basicp()->keyword());
        }
        UASSERT_OBJ(dtypepr->width() == varp->width(), varp, "The shape has another width");
        varp->dtypep(dtypepr);
        varp->vhdlShapep(nullptr);
    }
    for (AstVarScope* const vscp : vscps) vscp->dtypep(vscp->varp()->dtypep());
    s_shapeps.clear();
    V3Global::dumpCheckGlobalTree("vhdlshape", 0, dumpTreeEitherLevel() >= 6);
}
