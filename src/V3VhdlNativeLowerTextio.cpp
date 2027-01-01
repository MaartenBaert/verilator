// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL frontend lowering: std.textio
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
// Lowers the run-time use of std.textio in a process. A `line` is a string
// variable and a `text` file is the integer descriptor $fopen returns. Each
// operation is built from the file and string system functions the SystemVerilog
// front end also produces, so nothing below the frontend knows about textio.
// `read` and its relatives take the front of the line with a loop over its characters.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3VhdlNativeLowerImpl.h"

#include <algorithm>

namespace vhdlnative {

bool Lowering::appendWriteValue(const Expr& expr, std::string& fmt, AstNodeExpr*& argsp, int field,
                                bool left) {
    FileLine* const flp = expr.flp;
    if ((expr.kind == Expr::PAREN || expr.kind == Expr::QUAL) && expr.a) {
        return appendWriteValue(*expr.a, fmt, argsp, field, left);
    }
    // to_string of a boolean is its image, whose length only the value gives
    if (isToStringCall(expr) && expr.args.size() == 1 && isBooleanType(expr.args[0]->basep)) {
        return appendWriteValue(*expr.args[0], fmt, argsp, field, left);
    }
    std::string staticFmt;
    if (appendStaticReportText(expr, staticFmt)) {
        // A field wider than the text pads it to that width (IEEE 1076-2008 16.4)
        size_t length = 0;
        for (const char c : staticFmt) length += c == '%' ? 0 : 1;
        length += std::count(staticFmt.begin(), staticFmt.end(), '%') / 2;
        const std::string padding(field > static_cast<int>(length) ? field - length : 0, ' ');
        fmt += left ? staticFmt + padding : padding + staticFmt;
        return true;
    }
    // The image of an enumeration or character value is written from its literals (IEEE
    // 1076-2008 16.2.2)
    VType enumType;
    bool enumImage = false;
    if (expr.kind == Expr::ATTR && expr.text == "image" && expr.args.size() == 1) {
        enumImage = formalType(specOf(*expr.a, flp), enumType)
                    && (enumType.kind == VType::ENUM || enumType.isCharacter());
    }
    AstNodeExpr* const valuep
        = enumImage ? lowerEnumImage(expr, enumType) : lowerExpr(expr, nullptr);
    if (!valuep) return false;
    if (isNullDType(valuep->dtypep())) {  // No characters, only the field
        valuep->deleteTree();
        fmt += std::string(static_cast<std::size_t>(std::max(field, 0)), ' ');
        return true;
    }
    VType type;
    if (!actualType(expr, type)) type = typeOfLowered(expr, valuep);
    const auto take = [&](char conv, AstNodeExpr* argp) {
        // %b pads with zeros, where a field pads with spaces
        if (field > 0 && conv == 'b') {
            argp->deleteTree();
            unsupportedError(flp, "write of a bit value with a field width");
            return false;
        }
        AstConst* const constp = conv == 'b' ? foldStatic(argp) : nullptr;
        if (constp) {
            argp->deleteTree();
            fmt += logicTextOfConst(constp);
            constp->deleteTree();
            return true;
        }
        if (field > 0) {
            fmt += std::string{left ? "%-" : "%"} + std::to_string(field) + conv;
        } else {
            fmt += conv == 'd' ? "%0d" : std::string{'%', conv};
        }
        argsp = AstNode::addNext<AstNodeExpr, AstNodeExpr>(argsp, argp);
        return true;
    };
    if (type.kind == VType::INT && !type.isPhysical()) return take('d', valuep);
    // %c ignores a width
    if (type.isCharacter() && type.width == 8) { return take(field > 0 ? 's' : 'c', valuep); }
    if ((type.kind == VType::LOGIC || type.kind == VType::BIT || type.kind == VType::BOOLEAN)
        && type.width == 1) {
        if (!isBooleanType(expr.basep)) return take('b', valuep);
        const auto textOf = [&](const char* text) -> AstNodeExpr* {
            AstNodeExpr* const stringp = new AstCvtPackString{flp, makeStringConst(flp, text)};
            stringp->dtypep(findBasic(flp, VBasicDTypeKwd::STRING));
            return stringp;
        };
        AstNodeExpr* const truep = textOf("true");
        AstNodeExpr* const falsep = textOf("false");
        AstNodeExpr* const condp = new AstCond{flp, valuep, truep, falsep};
        condp->dtypep(truep->dtypep());
        return take('s', condp);
    }
    // A string is a vector of character codes, which %s prints as text
    if (type.isString() && type.elemWidth == 8) return take('s', valuep);
    if (type.kind == VType::VECTOR && !type.isString()) return take('b', valuep);
    valuep->deleteTree();
    unsupportedError(flp, "write of a value of this type to a line");
    return false;
}

//! Append the text of an argument of `write`. A string made of parts, or of the image of a value,
//! has the text that it has in a report.
bool Lowering::appendLineText(const Expr& expr, std::string& fmt, AstNodeExpr*& argsp,
                              const int field, const bool left) {
    const Expr* textp = &expr;
    while (textp->a
           && (textp->kind == Expr::PAREN
               || (textp->kind == Expr::QUAL && leavesBoundsOpen(textp->declp)))) {
        textp = textp->a.get();
    }
    const bool built = (textp->kind == Expr::BINARY && textp->text == "&")
                       || (textp->kind == Expr::ATTR && textp->text == "image")
                       || isToStringCall(*textp);
    if (!built || !textp->basep || !textp->basep->isPredefined("string")) {
        return appendWriteValue(expr, fmt, argsp, field, left);
    }
    std::string textFmt;
    AstNodeExpr* textArgsp = nullptr;
    FileLine* failp = nullptr;
    if (!appendReportText(*textp, textFmt, textArgsp, failp)) {
        if (textArgsp) textArgsp->deleteTree();
        unsupportedError(failp ? failp : expr.flp, "run-time text in a 'write'");
        return false;
    }
    if (field) {
        textArgsp = new AstSFormatF{expr.flp, textFmt, false, textArgsp};
        textFmt = std::string{left ? "%-" : "%"} + std::to_string(field) + "s";
    }
    fmt += textFmt;
    argsp = AstNode::addNextNull(argsp, textArgsp);
    return true;
}

//! The text that std.textio writes for a time: a decimal number of the unit, with as many
//! digits after the point as it needs (IEEE 1076-2008 16.4)
AstNodeExpr* Lowering::timeText(FileLine* flp, AstNodeExpr* valuep, int64_t unit,
                                const std::string& unitName) {
    AstNodeDType* const timeDtp = timeType(flp).dtp;
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    const auto rest = [&](int64_t divisor) {
        AstNodeExpr* const restp
            = new AstModDivS{flp, valuep->cloneTree(false), makeTimeConst(flp, divisor)};
        restp->dtypep(timeDtp);
        return restp;
    };
    const auto isNegative = [&](AstNodeExpr* exprp) {
        AstNodeExpr* const testp = new AstLtS{flp, exprp, makeTimeConst(flp, 0)};
        testp->dtypep(bitDtp);
        return testp;
    };
    const auto magnitude = [&](AstNodeExpr* exprp) {
        AstNodeExpr* const negatedp = new AstNegate{flp, exprp->cloneTree(false)};
        negatedp->dtypep(timeDtp);
        AstNodeExpr* const absp
            = new AstCond{flp, isNegative(exprp->cloneTree(false)), negatedp, exprp};
        absp->dtypep(timeDtp);
        return absp;
    };
    const auto divide = [&](AstNodeExpr* exprp, int64_t divisor) {
        AstNodeExpr* const quotientp = new AstDivS{flp, exprp, makeTimeConst(flp, divisor)};
        quotientp->dtypep(timeDtp);
        return quotientp;
    };
    const auto choose = [&](AstNodeExpr* condp, AstNodeExpr* thenp, AstNodeExpr* elsep) {
        AstCond* const chosenp = new AstCond{flp, condp, thenp, elsep};
        chosenp->dtypeFrom(thenp);
        return chosenp;
    };
    AstNodeExpr* textp = nullptr;
    int digits = 0;
    for (int64_t divisor = unit; divisor > 1; divisor /= 10) ++digits;
    for (int64_t step = 1; step <= unit; step *= 10, --digits) {
        const std::string fmt = digits ? "%s%0d.%0" + std::to_string(digits) + "d " : "%s%0d ";
        AstNodeExpr* argsp = choose(isNegative(valuep->cloneTree(false)),
                                    new AstConst{flp, AstConst::String{}, "-"},
                                    new AstConst{flp, AstConst::String{}, ""});
        argsp = AstNode::addNext<AstNodeExpr, AstNodeExpr>(
            argsp, magnitude(divide(valuep->cloneTree(false), unit)));
        if (digits) {
            argsp = AstNode::addNext<AstNodeExpr, AstNodeExpr>(
                argsp, magnitude(divide(rest(unit), step)));
        }
        AstNodeExpr* const formatp = new AstSFormatF{flp, fmt + unitName, false, argsp};
        if (!textp) {
            textp = formatp;
            continue;
        }
        AstNodeExpr* const exactp = new AstEq{flp, rest(step), makeTimeConst(flp, 0)};
        exactp->dtypep(bitDtp);
        textp = choose(exactp, formatp, textp);
    }
    VL_DO_DANGLING(valuep->deleteTree(), valuep);
    return textp;
}

//! `write (line, time [, justified [, field [, unit]]])`; the unit is a nanosecond by default
AstNodeExpr* Lowering::lowerTimeWrite(const Expr& call) {
    FileLine* const flp = call.flp;
    const VType type = timeType(flp);
    std::string unitName = "ns";
    int64_t unit = 1000000;
    if (const Expr* const unitp = actualOf(call, 4)) {
        const Expr& unitExpr = *unitp;
        // Minutes and hours have no decimal places
        if (unitExpr.kind != Expr::NAME || !unitValue(unitExpr, unit) || unit % 60 == 0) {
            unsupportedError(unitExpr.flp, "'write' of a time in this unit");
            return nullptr;
        }
        unitName = unitExpr.declp->targetp()->name;
    }
    AstNodeExpr* const valuep = lowerExpr(*call.args[1], &type);
    return valuep ? timeText(flp, valuep, unit, unitName) : nullptr;
}

bool Lowering::isTextioProcedure(const std::string& name) {
    static const std::set<std::string> names{"deallocate", "file_close", "file_open", "hwrite",
                                             "owrite",     "readline",   "sread",     "swrite",
                                             "tee",        "write",      "writeline"};
    return names.count(name) != 0 || digitBits(name) != 0;
}

//! Whether statements read a file, or a subprogram that they call does
bool Lowering::readsText(const std::vector<StmtP>& stmts) const {
    DeclSet names;
    const std::function<void(const std::vector<StmtP>&)> add
        = [&](const std::vector<StmtP>& list) {
              for (const StmtP& stmtp : list) {
                  if (!stmtp) continue;
                  for (const Expr* const exprp : expressionsOf(*stmtp)) {
                      collectExprNames(*exprp, names);
                  }
                  for (const auto& branch : stmtp->branches) add(branch.second);
                  for (const auto& item : stmtp->caseItems) add(item.second);
                  add(stmtp->body);
              }
          };
    add(stmts);
    std::set<SubprogramText> seen;
    const std::function<bool(const Declaration&, const ScopeSave*)> reads
        = [&](const Declaration& decl, const ScopeSave* scopep) {
              if (!decl.isSubprogram()) return false;
              const SubprogramRef ref = calledRef(decl, scopep);
              if (ref.standardp) {
                  const std::string& name = ref.standardp->name;
                  return name == "endfile" || name == "readline" || digitBits(name) != 0;
              }
              if (!seen.insert(textOf(ref)).second) return false;
              const ScopeSave& scope = declaredScope(ref);
              return std::any_of(ref.declp->named.begin(), ref.declp->named.end(),
                                 [&](const Declaration* declp) { return reads(*declp, &scope); });
          };
    return std::any_of(names.begin(), names.end(), [&](const Declaration* const declp) {
        return declp && reads(*declp->targetp(), nullptr);
    });
}

//! A module variable that holds a value the lowered textio statements pass along
AstVar* Lowering::textioVar(FileLine* flp, const char* role, AstNodeDType* dtp) {
    AstVar* const varp = new AstVar{flp, VVarType::VAR,
                                    "__Vtio_" + std::to_string(++m_loopSeq) + "__" + role, dtp};
    m_modp->addStmtsp(varp);
    return varp;
}

//! Whether a name denotes the file `output` of package textio
static bool isStandardOutput(const Expr& name) {
    const Declaration* const declp = name.declp ? name.declp->targetp() : nullptr;
    return declp && declp->standard && declp->name == "output";
}

//! The variable a name of a `line` or a `text` file denotes, or null with a diagnostic
AstVar* Lowering::textioObject(const Expr& expr, VType::Kind kind, FileLine* flp) {
    AstVar* const varp = expr.kind == Expr::NAME ? visibleVar(expr) : nullptr;
    VType type;  // Also of a formal, which only the inline binding names
    if (!varp || !actualType(expr, type) || type.kind != kind) {
        unsupportedError(flp, std::string{"textio operation on an object that is not "}
                                  + (kind == VType::LINE ? "a line variable" : "a file"));
        return nullptr;
    }
    return varp;
}

AstNodeStmt* Lowering::lowerTextioCall(const Stmt& stmt, const Expr& call) {
    const std::string& name = call.text;
    const std::vector<Declaration::Formal>& formals = call.declp->targetp()->formals;
    if (std::any_of(formals.begin(), formals.end(), [](const Declaration::Formal& formal) {
            return isFixedType(formal.typep);  // Whose text shows the binary point
        })) {
        unsupportedError(call.flp, "'" + name + "' of a fixed-point value");
        return nullptr;
    }
    // swrite is the alias of write for a string (IEEE 1076-2008 16.4)
    if (name == "write" || name == "swrite") return lowerTextWrite(stmt, call, "");
    if (name == "hwrite") return lowerTextWrite(stmt, call, "to_hstring");
    if (name == "owrite") return lowerTextWrite(stmt, call, "to_ostring");
    if (name == "writeline" || name == "tee") return lowerWriteline(stmt, call, name == "tee");
    if (name == "deallocate") return lowerDeallocate(stmt, call);
    if (name == "readline") return lowerReadline(stmt, call);
    if (const int bits = digitBits(name)) return lowerTextRead(stmt, call, bits);
    if (name == "sread") {
        unsupportedError(call.flp, "'sread'");
        return nullptr;
    }
    return lowerFileOpenClose(stmt, call, name == "file_open");
}

//! `write (file, string)` of a TEXT file writes the characters alone (IEEE 1076-2008 5.5.2),
//! so without ending a line
AstNodeStmt* Lowering::lowerFileWrite(const Stmt& stmt, const Expr& call) {
    FileLine* const flp = stmt.flp;
    AstNodeExpr* filep = nullptr;  // Null prints to the standard output
    if (!isStandardOutput(*call.args[0])) {
        AstVar* const filevarp = textioObject(*call.args[0], VType::FILE, flp);
        if (!filevarp) return nullptr;
        filep = new AstVarRef{flp, filevarp, VAccess::READ};
    }
    std::string fmt;
    AstNodeExpr* argsp = nullptr;
    if (!appendLineText(*call.args[1], fmt, argsp, 0, false)) {
        if (filep) filep->deleteTree();
        if (argsp) argsp->deleteTree();
        return nullptr;
    }
    AstNodeStmt* const pendingp = takePendingStmts();
    AstNodeStmt* const writep = new AstDisplay{flp, VDisplayType::DT_WRITE, fmt, filep, argsp};
    return pendingp ? AstNode::addNext<AstNodeStmt, AstNodeStmt>(pendingp, writep) : writep;
}

//! `write (line, value [, justified [, field]])`; hwrite and owrite write the value through
//! `conversion`
AstNodeStmt* Lowering::lowerTextWrite(const Stmt& stmt, const Expr& call,
                                      const std::string& conversion) {
    FileLine* const flp = stmt.flp;
    VType valueType;
    const bool isTime = conversion.empty() && call.args.size() > 1
                        && actualType(*call.args[1], valueType) && valueType.isPhysical()
                        && valueType.literals.empty();
    const Expr* const justp = actualOf(call, 2);
    const Expr* const fieldp = actualOf(call, 3);
    if (call.args.size() < 2 || (!isTime && actualOf(call, 4))) {
        unsupportedError(flp, "'write' with this argument list");
        return nullptr;
    }
    const Expr& target = *call.args[0];
    const VType* const targetTypep = typeOfName(target);
    if (conversion.empty() && call.args.size() == 2
        && (isStandardOutput(target) || (targetTypep && targetTypep->kind == VType::FILE))) {
        return lowerFileWrite(stmt, call);
    }
    AstVar* const linep = textioObject(*call.args[0], VType::LINE, flp);
    if (!linep) return nullptr;
    std::string fmt = "%s";
    AstNodeExpr* argsp = new AstVarRef{flp, linep, VAccess::READ};
    // write (L, VALUE, JUSTIFIED := RIGHT, FIELD := 0)
    bool left = false;
    int64_t field = 0;
    if (justp) {
        if (justp->kind != Expr::NAME || (justp->text != "left" && justp->text != "right")) {
            unsupportedError(flp, "'write' with a justification that is not left or right");
            argsp->deleteTree();
            return nullptr;
        }
        left = justp->text == "left";
    }
    if (fieldp && (!staticIntFold(*fieldp, field) || field < 0)) {
        unsupportedError(flp, "'write' with a field width that is not a constant");
        argsp->deleteTree();
        return nullptr;
    }
    if (isTime) {
        AstNodeExpr* const textp = lowerTimeWrite(call);
        if (!textp) {
            argsp->deleteTree();
            return nullptr;
        }
        const std::string width = field ? std::to_string(field) : "";
        argsp = AstNode::addNext<AstNodeExpr, AstNodeExpr>(argsp, textp);
        return takePendingFor(new AstSFormat{
            flp, new AstSFormatF{flp, (left ? "%s%-" : "%s%") + width + "s", false, argsp},
            new AstVarRef{flp, linep, VAccess::WRITE}});
    }
    const Expr* valuep = call.args[1].get();
    Expr converted{Expr::CALL};
    if (!conversion.empty()) {
        // The function for this type is in the package of the type
        const TypeDef* const typep = call.declp->targetp()->formals[1].typep;
        const DeclarationList& functions = typep->regionp->declared(conversion);
        const auto it = std::find_if(functions.begin(), functions.end(), [&](const auto* declp) {
            return declp->formals.size() == 1 && declp->formals[0].typep == typep;
        });
        UASSERT_OBJ(it != functions.end(), flp, "No function '" << conversion << "'");
        converted.flp = valuep->flp;
        converted.spelling = conversion;
        converted.args.push_back(cloneExpr(*valuep));
        converted.basep = (*it)->typep;
        rewriteCall(converted, **it);
        valuep = &converted;
    }
    if (!appendLineText(*valuep, fmt, argsp, static_cast<int>(field), left)) {
        argsp->deleteTree();
        return nullptr;
    }
    AstNodeStmt* const pendingp = takePendingStmts();
    AstNodeStmt* const writep = new AstSFormat{flp, new AstSFormatF{flp, fmt, false, argsp},
                                               new AstVarRef{flp, linep, VAccess::WRITE}};
    return pendingp ? AstNode::addNext<AstNodeStmt, AstNodeStmt>(pendingp, writep) : writep;
}

AstNodeStmt* Lowering::makeClearLine(FileLine* flp, AstVar* linep) {
    return new AstSFormat{flp, new AstSFormatF{flp, "", false, nullptr},
                          new AstVarRef{flp, linep, VAccess::WRITE}};
}

//! `deallocate (l)` of a line leaves it empty
AstNodeStmt* Lowering::lowerDeallocate(const Stmt& stmt, const Expr& call) {
    if (call.args.size() != 1) {
        unsupportedError(stmt.flp, "'deallocate' with this argument list");
        return nullptr;
    }
    AstVar* const linep = textioObject(*call.args[0], VType::LINE, stmt.flp);
    return linep ? makeClearLine(stmt.flp, linep) : nullptr;
}

//! `writeline (f, l)`, and `tee (f, l)`, which also prints to the standard output
AstNodeStmt* Lowering::lowerWriteline(const Stmt& stmt, const Expr& call, bool tee) {
    FileLine* const flp = stmt.flp;
    if (call.args.size() != 2) {
        unsupportedError(flp, std::string{"'"} + (tee ? "tee" : "writeline")
                                  + "' with this argument list");
        return nullptr;
    }
    // Printing the line empties it
    AstVar* const linep = textioObject(*call.args[1], VType::LINE, flp);
    if (!linep) return nullptr;
    AstNodeExpr* filep = nullptr;  // Null prints to the standard output
    if (!isStandardOutput(*call.args[0])) {
        AstVar* const filevarp = textioObject(*call.args[0], VType::FILE, flp);
        if (!filevarp) return nullptr;
        filep = new AstVarRef{flp, filevarp, VAccess::READ};
    }
    AstNodeStmt* stmtsp = new AstDisplay{flp, VDisplayType::DT_DISPLAY, "%s", filep,
                                         new AstVarRef{flp, linep, VAccess::READ}};
    if (tee && filep) {
        AstNodeStmt* const echop = new AstDisplay{flp, VDisplayType::DT_DISPLAY, "%s", nullptr,
                                                  new AstVarRef{flp, linep, VAccess::READ}};
        stmtsp = AstNode::addNext<AstNodeStmt, AstNodeStmt>(stmtsp, echop);
    }
    return AstNode::addNext<AstNodeStmt, AstNodeStmt>(stmtsp, makeClearLine(flp, linep));
}

//! `file_open ([status,] f, name [, mode])` and `file_close (f)`
AstNodeStmt* Lowering::lowerFileOpenClose(const Stmt& stmt, const Expr& call, bool open) {
    FileLine* const flp = stmt.flp;
    const std::size_t first = call.declp->targetp()->formals[0].isFile ? 0 : 1;
    AstVar* const filevarp = textioObject(*actualOf(call, first), VType::FILE, flp);
    if (!filevarp) return nullptr;
    if (!open) return makeFileClose(flp, filevarp);
    return makeFileOpen(flp, filevarp, *actualOf(call, first + 1), actualOf(call, first + 2),
                        first ? actualOf(call, 0) : nullptr, true);
}

//! How $fopen names a value of file_open_kind. A declaration without `open` reads (IEEE 1076-2008
//! 6.4.2.5).
bool Lowering::fileOpenMode(const Expr* modep, char& mode) {
    int64_t position = 0;
    if (modep && !staticIntFold(*modep, position)) return false;
    mode = std::string{"rwa"}.at(static_cast<std::size_t>(position));
    return true;
}

//! Close a file, and forget it: a later file may get the same descriptor
AstNodeStmt* Lowering::makeFileClose(FileLine* flp, AstVar* filevarp) {
    return AstNode::addNext<AstNodeStmt, AstNodeStmt>(
        new AstFClose{flp, new AstVarRef{flp, filevarp, VAccess::READ}},
        makeFileClosed(flp, filevarp));
}

//! Start without an open file
AstNodeStmt* Lowering::makeFileClosed(FileLine* flp, AstVar* filevarp) {
    return new AstAssign{flp, new AstVarRef{flp, filevarp, VAccess::WRITE}, makeIntConst(flp, 0)};
}

//! End the run with an error, as a failing assertion does. `argsp` are the values in `fmt`.
AstNodeStmt* Lowering::failRun(FileLine* flp, const std::string& fmt, AstNodeExpr* argsp) {
    AstNodeStmt* const stmtsp = AstNode::addNext<AstNodeStmt, AstNodeStmt>(
        new AstDisplay{flp, VDisplayType::DT_FATAL, fmt, nullptr, argsp, 'd'},
        new AstStop{flp, true});
    return AstNode::addNextNull(stmtsp, endRun(flp));
}

//! The variable with the name of a file, for messages
AstVar* Lowering::fileNameVar(FileLine* flp, const AstVar* filevarp) {
    AstVar*& varp = m_fileNameps[filevarp];
    if (!varp) varp = textioVar(flp, "name", findBasic(flp, VBasicDTypeKwd::STRING));
    return varp;
}

//! Assign what a procedure of textio returns
AstNodeStmt* Lowering::assignTo(FileLine* flp, const Expr& place, AstNodeExpr* valuep) {
    AstNodeExpr* const placep = lowerDesignator(place, true);
    if (!placep) {
        valuep->deleteTree();
        return nullptr;
    }
    const VType type = typeOfLowered(place, placep);
    return newVariableAssign(flp, placep, resizeExpr(valuep, type, flp));
}

//! `f = $fopen (name, mode)`. Without a place for the status, a failure ends the run. A call may
//! find the file open, but a declaration does not.
AstNodeStmt* Lowering::makeFileOpen(FileLine* flp, AstVar* filevarp, const Expr& nameExpr,
                                    const Expr* modep, const Expr* statusp, bool isCall) {
    char mode = 0;
    if (!fileOpenMode(modep, mode)) {
        unsupportedError(modep->flp, "file open mode that is not static");
        return nullptr;
    }
    AstNodeExpr* const namep = lowerExpr(nameExpr, nullptr);
    if (!namep) return nullptr;
    AstNodeExpr* const textp = new AstCvtPackString{flp, namep};
    textp->dtypep(findBasic(flp, VBasicDTypeKwd::STRING));
    AstVar* const namevarp = fileNameVar(flp, filevarp);
    const auto nameRef = [&]() { return new AstVarRef{flp, namevarp, VAccess::READ}; };
    const auto fileRef = [&]() { return new AstVarRef{flp, filevarp, VAccess::READ}; };
    AstNodeStmt* const stmtsp
        = new AstAssign{flp, new AstVarRef{flp, namevarp, VAccess::WRITE}, textp};
    AstNode::addNext<AstNodeStmt, AstNodeStmt>(
        stmtsp,
        new AstAssign{flp, new AstVarRef{flp, filevarp, VAccess::WRITE},
                      new AstFOpen{flp, nameRef(), makeStringConst(flp, std::string{mode})}});
    // Positions of file_open_status
    enum : uint8_t { OPEN_OK = 0, STATUS_ERROR = 1, NAME_ERROR = 2 };
    const auto setStatus = [&](int position) {
        const VType type = predefinedEnum(flp, m_std.fileStatusp);
        return assignTo(flp, *statusp, makeEnumConst(flp, type, position));
    };
    AstNodeExpr* const failedp = new AstEq{flp, fileRef(), makeIntConst(flp, 0)};
    failedp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
    AstNode::addNext<AstNodeStmt, AstNodeStmt>(
        stmtsp, new AstIf{flp, failedp,
                          statusp ? setStatus(NAME_ERROR)
                                  : failRun(flp, "Cannot open file \"%s\"", nameRef()),
                          statusp ? setStatus(OPEN_OK) : nullptr});
    if (!isCall) return takePendingFor(stmtsp);
    // A file that is open stays as it is (IEEE 1076-2008 5.5.2)
    AstNodeExpr* const isOpenp = new AstNeq{flp, fileRef(), makeIntConst(flp, 0)};
    isOpenp->dtypep(findBasic(flp, VBasicDTypeKwd::LOGIC));
    AstNodeStmt* const refusep
        = statusp ? setStatus(STATUS_ERROR)
                  : failRun(flp, "file_open of a file that is open, \"%s\"", nameRef());
    return takePendingFor(new AstIf{flp, isOpenp, refusep, stmtsp});
}

//! `readline (f, l)`: the next line of the file without the characters that end it
AstNodeStmt* Lowering::lowerReadline(const Stmt& stmt, const Expr& call) {
    FileLine* const flp = stmt.flp;
    if (call.args.size() != 2) {
        unsupportedError(flp, "'readline' with this argument list");
        return nullptr;
    }
    AstVar* const filevarp = textioObject(*call.args[0], VType::FILE, flp);
    AstVar* const linep = textioObject(*call.args[1], VType::LINE, flp);
    if (!filevarp || !linep) return nullptr;
    AstNodeDType* const intDtp = findBasic(flp, VBasicDTypeKwd::INT);
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    const auto typed = [](AstNodeExpr* nodep, AstNodeDType* dtp) {
        nodep->dtypep(dtp);
        return nodep;
    };
    const auto lineRef = [&](VAccess access) { return new AstVarRef{flp, linep, access}; };
    const auto lenp = [&]() { return new AstLenN{flp, lineRef(VAccess::READ)}; };
    AstVar* const countp = textioVar(flp, "count", intDtp);
    AstNodeStmt* stmtsp = new AstAssign{
        flp, new AstVarRef{flp, countp, VAccess::WRITE},
        new AstFGetS{flp, lineRef(VAccess::WRITE), new AstVarRef{flp, filevarp, VAccess::READ}}};
    const auto add = [&](AstNodeStmt* stmtp) { AstNode::addNext(stmtsp, stmtp); };
    AstNodeExpr* const emptyp = typed(
        new AstEq{flp, new AstVarRef{flp, countp, VAccess::READ}, makeIntConst(flp, 0)}, bitDtp);
    add(new AstIf{flp, emptyp,
                  failRun(flp, "readline at the end of file \"%s\"",
                          new AstVarRef{flp, fileNameVar(flp, filevarp), VAccess::READ}),
                  nullptr});
    // $fgets keeps the newline, and the carriage return of a file from Windows before it
    for (const char ending : {'\n', '\r'}) {
        AstNodeExpr* const lastp
            = new AstGetcN{flp, lineRef(VAccess::READ),
                           typed(new AstSub{flp, lenp(), makeIntConst(flp, 1)}, intDtp)};
        AstNodeExpr* const endsp = typed(
            new AstLogAnd{
                flp, typed(new AstGtS{flp, lenp(), makeIntConst(flp, 0)}, bitDtp),
                typed(new AstEq{flp, new AstExtend{flp, lastp, 32}, makeIntConst(flp, ending)},
                      bitDtp)},
            bitDtp);
        add(new AstIf{
            flp, endsp,
            new AstAssign{
                flp, lineRef(VAccess::WRITE),
                new AstSubstrN{flp, lineRef(VAccess::READ), makeIntConst(flp, 0),
                               typed(new AstSub{flp, lenp(), makeIntConst(flp, 2)}, intDtp)}},
            nullptr});
    }
    return stmtsp;
}

//! `endfile (f)`: the next character is peeked, as $feof is true only after a read hit the end
AstNodeExpr* Lowering::lowerEndfile(const Expr& expr) {
    FileLine* const flp = expr.flp;
    if (expr.args.size() != 1) {
        unsupportedError(flp, "'endfile' with this argument list");
        return nullptr;
    }
    AstVar* const filevarp = textioObject(*expr.args[0], VType::FILE, flp);
    if (!filevarp) return nullptr;
    AstNodeDType* const intDtp = findBasic(flp, VBasicDTypeKwd::INT);
    AstNodeDType* const bitDtp = findBasic(flp, VBasicDTypeKwd::LOGIC);
    AstVar* const charp = textioVar(flp, "peek", intDtp);
    AstVar* const unusedp = textioVar(flp, "unget", intDtp);
    const auto charRef = [&](VAccess access) { return new AstVarRef{flp, charp, access}; };
    addPendingStmt(new AstAssign{flp, charRef(VAccess::WRITE),
                                 new AstFGetC{flp, new AstVarRef{flp, filevarp, VAccess::READ}}});
    AstNodeExpr* const hasCharp = new AstNeq{flp, charRef(VAccess::READ), makeIntConst(flp, -1)};
    hasCharp->dtypep(bitDtp);
    addPendingStmt(
        new AstIf{flp, hasCharp,
                  new AstAssign{flp, new AstVarRef{flp, unusedp, VAccess::WRITE},
                                new AstFUngetC{flp, new AstVarRef{flp, filevarp, VAccess::READ},
                                               charRef(VAccess::READ)}},
                  nullptr});
    AstNodeExpr* const atEndp = new AstEq{flp, charRef(VAccess::READ), makeIntConst(flp, -1)};
    atEndp->dtypep(bitDtp);
    return atEndp;
}

//######################################################################
// Reading a value from a line

//! Characters of std_ulogic that read as 0, as there are two states
static const char* const UNKNOWN_CHARS = "UXZWL-";

//! Collects the statements that take one value from the front of a line (IEEE 1076-2008 16.4).
//! They advance a position in the line, and clear a flag if there is no such value.
class Lowering::LineReader final {
    Lowering& m_lowering;  // Makes the variables and the types
    FileLine* const m_flp;  // The call
    AstNodeDType* const m_intDtp;  // Of positions and digits
    AstNodeDType* const m_bitDtp;  // Of flags
    AstVar* const m_linep;  // The line
    AstVar* const m_posp;  // The next character
    AstVar* const m_okp;  // Whether all is well so far
    AstNodeStmt* m_stmtsp = nullptr;  // What is made, in order

public:
    LineReader(Lowering& lowering, FileLine* flp, AstVar* linep)
        : m_lowering{lowering}
        , m_flp{flp}
        , m_intDtp{lowering.findBasic(flp, VBasicDTypeKwd::INT)}
        , m_bitDtp{lowering.findBasic(flp, VBasicDTypeKwd::LOGIC)}
        , m_linep{linep}
        , m_posp{lowering.textioVar(flp, "pos", m_intDtp)}
        , m_okp{lowering.textioVar(flp, "ok", m_bitDtp)} {
        add(assign(m_posp, intConst(0)));
        add(assign(m_okp, m_lowering.bitConst(m_flp, '1')));
    }
    void add(AstNodeStmt* stmtp) { m_stmtsp = AstNode::addNextNull(m_stmtsp, stmtp); }
    AstNodeStmt* take() { return std::exchange(m_stmtsp, nullptr); }
    AstNodeExpr* ok() const { return ref(m_okp); }

    AstNodeExpr* ref(AstVar* varp, VAccess access = VAccess::READ) const {
        return new AstVarRef{m_flp, varp, access};
    }
    AstNodeStmt* assign(AstVar* varp, AstNodeExpr* valuep) const {
        return new AstAssign{m_flp, ref(varp, VAccess::WRITE), valuep};
    }

private:
    AstNodeExpr* intConst(int64_t value) const { return m_lowering.makeIntConst(m_flp, value); }
    static AstNodeExpr* typed(AstNodeExpr* nodep, AstNodeDType* dtp) {
        nodep->dtypep(dtp);
        return nodep;
    }
    AstNodeExpr* test(AstNodeExpr* nodep) const { return typed(nodep, m_bitDtp); }
    AstNodeExpr* number(AstNodeExpr* nodep) const { return typed(nodep, m_intDtp); }
    AstNodeExpr* both(AstNodeExpr* lhsp, AstNodeExpr* rhsp) const {
        return test(new AstLogAnd{m_flp, lhsp, rhsp});
    }
    AstNodeExpr* either(AstNodeExpr* lhsp, AstNodeExpr* rhsp) const {
        return test(new AstLogOr{m_flp, lhsp, rhsp});
    }
    AstNodeExpr* negated(AstNodeExpr* condp) const { return test(new AstLogNot{m_flp, condp}); }
    AstNodeExpr* isEqual(AstNodeExpr* lhsp, int64_t value) const {
        return test(new AstEq{m_flp, lhsp, intConst(value)});
    }
    AstNodeStmt* bump(AstVar* varp) const {
        return assign(varp, number(new AstAdd{m_flp, ref(varp), intConst(1)}));
    }
    AstNodeStmt* fail() const { return assign(m_okp, m_lowering.bitConst(m_flp, '0')); }
    AstNodeExpr* length() const { return new AstLenN{m_flp, ref(m_linep)}; }
    AstNodeExpr* inLine() const { return test(new AstLtS{m_flp, ref(m_posp), length()}); }
    //! Code of the character after the next `offset` ones, 0 after the end of the line
    AstNodeExpr* peek(int offset = 0) const {
        AstNodeExpr* const indexp
            = offset ? number(new AstAdd{m_flp, ref(m_posp), intConst(offset)}) : ref(m_posp);
        return new AstExtend{m_flp, new AstGetcN{m_flp, ref(m_linep), indexp}, 32};
    }
    AstNodeExpr* isBetween(AstVar* varp, char first, char last) const {
        return both(test(new AstGteS{m_flp, ref(varp), intConst(first)}),
                    test(new AstLteS{m_flp, ref(varp), intConst(last)}));
    }
    AstNodeExpr* isOneOf(AstVar* varp, const std::string& chars) const {
        AstNodeExpr* condp = nullptr;
        for (const char c : chars) {
            AstNodeExpr* const samep = isEqual(ref(varp), c);
            condp = condp ? either(condp, samep) : samep;
        }
        return condp;
    }
    AstNodeExpr* choose(AstNodeExpr* condp, AstNodeExpr* thenp, AstNodeExpr* elsep) const {
        return number(new AstCond{m_flp, condp, thenp, elsep});
    }
    AstNodeStmt* loop(AstNodeExpr* testp, AstNodeStmt* bodyp) const {
        AstLoop* const loopp = new AstLoop{m_flp};
        loopp->addStmtsp(new AstLoopTest{m_flp, loopp, testp});
        loopp->addStmtsp(bodyp);
        return loopp;
    }
    static AstNodeStmt* list(std::initializer_list<AstNodeStmt*> stmtps) {
        AstNodeStmt* headp = nullptr;
        for (AstNodeStmt* const stmtp : stmtps) headp = AstNode::addNextNull(headp, stmtp);
        return headp;
    }
    AstVar* newInt(const char* role) const { return m_lowering.textioVar(m_flp, role, m_intDtp); }

public:
    void skipBlanks() {
        add(loop(both(inLine(), either(isEqual(peek(), ' '), isEqual(peek(), '\t'))),
                 bump(m_posp)));
    }

    //! Characters of `bits` bits each, the first one on the left. `logic` takes the other values
    //! of std_ulogic, and `separated` an underscore between two digits. Where the digits have more
    //! bits than the value, `isSigned` tells how they extend it.
    AstVar* readDigits(int width, int bits, bool logic, bool separated, bool isSigned) {
        const int count = (width + bits - 1) / bits;
        AstNodeDType* const dtp = m_lowering.findVectorWidth(m_flp, VBasicDTypeKwd::LOGIC,
                                                             VSigning::UNSIGNED, count * bits);
        AstVar* const valuep = m_lowering.textioVar(m_flp, "value", dtp);
        AstVar* const leftp = newInt("left");  // Digits to go
        AstVar* const charp = newInt("char");
        add(assign(valuep, zero(dtp)));
        add(assign(leftp, intConst(count)));
        AstNodeExpr* validp = nullptr;
        AstNodeExpr* digitp = nullptr;
        if (bits == 8) {
            digitp = ref(charp);
        } else if (bits == 1) {
            validp = isOneOf(charp, logic ? std::string{"01H"} + UNKNOWN_CHARS : "01");
            digitp = choose(isOneOf(charp, logic ? "1H" : "1"), intConst(1), intConst(0));
        } else {
            // The low bits of a letter are 1 to 6
            validp = bits == 4
                         ? either(isBetween(charp, '0', '9'),
                                  either(isBetween(charp, 'A', 'F'), isBetween(charp, 'a', 'f')))
                         : isBetween(charp, '0', '7');
            digitp = ref(charp);
            if (bits == 4) {
                digitp = choose(test(new AstGtS{m_flp, ref(charp), intConst('9')}),
                                number(new AstAdd{m_flp, digitp, intConst(9)}), ref(charp));
            }
            if (logic) {
                validp = either(validp, isOneOf(charp, "XZ"));
                digitp = choose(isOneOf(charp, "XZ"), intConst(0), digitp);
            }
        }
        // value[left * bits +: bits] = digit
        AstNodeExpr* const lsbp = number(new AstMul{m_flp, ref(leftp), intConst(bits)});
        AstNodeStmt* takep = list(
            {assign(leftp, number(new AstSub{m_flp, ref(leftp), intConst(1)})),
             new AstAssign{m_flp, new AstSel{m_flp, ref(valuep, VAccess::WRITE), lsbp, bits},
                           new AstSel{m_flp, digitp, 0, bits}}});
        if (separated) {
            AstVar* const openp = newInt("open");  // The last character was no digit
            add(assign(openp, intConst(1)));
            takep = list({assign(openp, intConst(0)), takep});
            takep = new AstIf{m_flp, both(isEqual(ref(charp), '_'), isEqual(ref(openp), 0)),
                              assign(openp, intConst(1)), new AstIf{m_flp, validp, takep, fail()}};
        } else if (validp) {
            takep = new AstIf{m_flp, validp, takep, fail()};
        }
        add(loop(both(ok(), test(new AstGtS{m_flp, ref(leftp), intConst(0)})),
                 new AstIf{m_flp, inLine(), list({assign(charp, peek()), bump(m_posp), takep}),
                           fail()}));
        if (const int extra = count * bits - width) {
            // The bits that the value has no place for have to be zero, or equal to its sign
            const int lsb = isSigned ? width - 1 : width;
            const auto cut
                = [&]() { return new AstSel{m_flp, ref(valuep), lsb, width + extra - lsb}; };
            AstNodeExpr* lostp = test(new AstRedOr{m_flp, cut()});
            if (isSigned) lostp = both(lostp, negated(test(new AstRedAnd{m_flp, cut()})));
            add(new AstIf{m_flp, lostp, fail(), nullptr});
        }
        add(new AstIf{m_flp, negated(ok()), assign(valuep, zero(dtp)), nullptr});
        return valuep;
    }

    //! An optional sign and decimal digits
    AstVar* readInteger() {
        AstNodeDType* const wideDtp
            = m_lowering.findVectorWidth(m_flp, VBasicDTypeKwd::LOGIC, VSigning::SIGNED, 64);
        const auto wide = [&](int64_t value) -> AstNodeExpr* {
            V3Number num{m_flp, 64, 0};
            num.setQuad(static_cast<uint64_t>(value));
            num.isSigned(true);
            return typed(new AstConst{m_flp, num}, wideDtp);
        };
        AstVar* const widep = m_lowering.textioVar(m_flp, "value", wideDtp);
        AstVar* const minusp = newInt("minus");
        AstVar* const charp = newInt("char");
        AstVar* const digitsp = newInt("digits");
        add(assign(widep, wide(0)));
        add(assign(digitsp, intConst(0)));
        add(assign(minusp, choose(isEqual(peek(), '-'), intConst(1), intConst(0))));
        add(new AstIf{m_flp, either(isEqual(peek(), '-'), isEqual(peek(), '+')), bump(m_posp),
                      nullptr});
        add(assign(charp, peek()));
        AstNodeExpr* const nextp = typed(
            new AstAdd{
                m_flp, typed(new AstMulS{m_flp, ref(widep), wide(10)}, wideDtp),
                typed(new AstExtendS{m_flp, number(new AstSub{m_flp, ref(charp), intConst('0')}),
                                     64},
                      wideDtp)},
            wideDtp);
        // A number that is too large already stays so
        const auto isLarge
            = [&]() { return test(new AstGtS{m_flp, ref(widep), wide(1LL << 31)}); };
        add(loop(isBetween(charp, '0', '9'),
                 list({new AstIf{m_flp, isLarge(), nullptr, assign(widep, nextp)},
                       assign(digitsp, intConst(1)), bump(m_posp), assign(charp, peek())})));
        AstNodeExpr* const limitp
            = typed(new AstAdd{m_flp, wide((1LL << 31) - 1),
                               typed(new AstExtendS{m_flp, ref(minusp), 64}, wideDtp)},
                    wideDtp);
        add(new AstIf{
            m_flp, either(isEqual(ref(digitsp), 0), test(new AstGtS{m_flp, ref(widep), limitp})),
            fail(), nullptr});
        AstVar* const valuep = newInt("integer");
        add(assign(valuep, number(new AstSel{m_flp, ref(widep), 0, 32})));
        add(new AstIf{m_flp, isEqual(ref(minusp), 1),
                      assign(valuep, number(new AstNegate{m_flp, ref(valuep)})), nullptr});
        return valuep;
    }

    //! `true` or `false`, in any case
    AstVar* readBoolean() {
        AstVar* const valuep = m_lowering.textioVar(m_flp, "value", m_bitDtp);
        const auto starts = [&](const std::string& word) {
            AstNodeExpr* condp = nullptr;
            for (std::size_t i = 0; i < word.size(); ++i) {
                AstNodeExpr* const lowerp
                    = number(new AstOr{m_flp, peek(static_cast<int>(i)), intConst(0x20)});
                AstNodeExpr* const samep = isEqual(lowerp, word[i]);
                condp = condp ? both(condp, samep) : samep;
            }
            return condp;
        };
        const auto skip = [&](int count) {
            return assign(m_posp, number(new AstAdd{m_flp, ref(m_posp), intConst(count)}));
        };
        add(assign(valuep, starts("true")));
        add(new AstIf{m_flp, ref(valuep), skip(4),
                      new AstIf{m_flp, starts("false"), skip(5), fail()}});
        return valuep;
    }

    //! Leave the rest of the line to the next read
    AstNodeStmt* cutLine() const {
        return assign(m_linep, new AstSubstrN{m_flp, ref(m_linep), ref(m_posp),
                                              number(new AstSub{m_flp, length(), intConst(1)})});
    }

private:
    AstNodeExpr* zero(AstNodeDType* dtp) const {
        AstConst* const constp = new AstConst{m_flp, V3Number{m_flp, dtp->width(), 0}};
        constp->dtypep(dtp);
        return constp;
    }
};

//! Bits that a procedure of textio reads from one character of a vector, 0 if it reads none
int Lowering::digitBits(const std::string& name) {
    return name == "read" || name == "bread" ? 1 : name == "oread" ? 3 : name == "hread" ? 4 : 0;
}

//! `read (l, value [, good])`, where `bits` is what one character of a vector has
AstNodeStmt* Lowering::lowerTextRead(const Stmt& stmt, const Expr& call, int bits) {
    FileLine* const flp = stmt.flp;
    if (call.args.size() < 2 || call.args.size() > 3) {
        unsupportedError(flp, "'" + call.text + "' with this argument list");
        return nullptr;
    }
    const Expr& target = *call.args[1];
    AstVar* const linep = textioObject(*call.args[0], VType::LINE, flp);
    if (!linep) return nullptr;
    VType type;
    if (!actualType(target, type) || !type.dtp) {
        unsupportedError(flp, "'" + call.text + "' into this type");
        return nullptr;
    }
    const bool isBoolean = isBooleanType(call.declp->targetp()->formals[1].typep);
    const bool isInteger = type.kind == VType::INT && !type.isPhysical();
    const bool isText = type.isCharacter() || (type.isString() && type.elemWidth == 8);
    const bool isDigits
        = type.kind == VType::LOGIC || type.kind == VType::BIT || type.kind == VType::VECTOR;
    if (!type.width || (!isBoolean && !isInteger && !isText && !isDigits)) {
        unsupportedError(flp, "'" + call.text + "' into this type");
        return nullptr;
    }
    // Those of textio end the run where there is no such value, and those of the packages of ieee
    // report an error, go on, and leave what they refused out of the line
    const bool logic = standardPackage(call) != "textio";
    LineReader reader{*this, flp, linep};
    if (!isText) reader.skipBlanks();
    AstVar* const valuep = isBoolean   ? reader.readBoolean()
                           : isInteger ? reader.readInteger()
                           : isText ? reader.readDigits(type.width, 8, false, false, false)
                                    : reader.readDigits(type.width, bits, logic, logic || bits > 1,
                                                        type.signing == VSigning::SIGNED);
    if (call.args.size() == 3) {
        reader.add(assignTo(flp, *call.args[2], reader.ok()));
    } else {
        const std::string fmt = call.text + " finds no such value in \"%s\"";
        AstNodeStmt* const reportp = logic ? new AstDisplay{flp,     VDisplayType::DT_ERROR, fmt,
                                                            nullptr, reader.ref(linep),      'd'}
                                           : failRun(flp, fmt, reader.ref(linep));
        reader.add(new AstIf{flp, reader.ok(), nullptr, reportp});
    }
    if (logic) {
        reader.add(reader.cutLine());
    } else {
        reader.add(new AstIf{flp, reader.ok(), reader.cutLine(), nullptr});
    }
    AstNodeExpr* resultp = reader.ref(valuep);
    if (isDigits && valuep->width() > type.width) {
        resultp = new AstSel{flp, resultp, 0, type.width};
    }
    reader.add(assignTo(flp, target, resultp));
    return takePendingFor(reader.take());
}

}  // namespace vhdlnative
