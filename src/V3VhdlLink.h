// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: VHDL-specific checks after V3LinkCells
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

#ifndef VERILATOR_V3VHDLLINK_H_
#define VERILATOR_V3VHDLLINK_H_

#include "config_build.h"
#include "verilatedos.h"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

class AstCell;
class AstNode;
class AstNodeModule;
class AstPin;
class AstVar;
class FileLine;
class V3Number;
class VSymEnt;

//! VHDL-specific check of the AST the frontend emitted.
//!
//! The control-file directives are applied by V3LinkParse, which runs on VHDL modules
//! too. What remains is the pre-width contract of the emitted AST, checked in every debug
//! build without needing --debug-check, and only on the modules this frontend produced,
//! since a mixed design also holds SystemVerilog modules still in parse shape.
class V3VhdlLink final {
    static void checkTypes(bool beforeParam) VL_MT_DISABLED;
    static void checkDefaults() VL_MT_DISABLED;

public:
    //! The names of an instance that are not written as the other language declares them
    class Spellings final {
        std::string m_list;  // Of these names

    public:
        void add(const std::string& written, const std::string& declared);
        //! The report of them, or "" if there are none
        std::string message(const std::string& what, const std::string& where) const;
        //! Report them, if there are any
        void warn(FileLine* flp, const std::string& what, const std::string& where) const;
    };
    //! What an instance in Verilog has to do with VHDL
    struct Boundary final {
        struct Use final {
            FileLine* flp = nullptr;  // Where to report it, null if there is no entity
            std::string what;  // The instance or the bind, for a message
            std::string entity;  // As declared
            Spellings spellings;  // Of the names that are known already
        };
        Use instance;  // It is one of this entity, so `.*` finds the names there in any case
        Use bound;  // A bind puts it into this entity, so it finds all names there in any case
    };
    //! What stands for an entity that has no module, so that nothing else takes its place. `why`
    //! is reported at each instance of it in the design.
    static AstNodeModule* newAbsent(FileLine* flp, const std::string& name,
                                    const std::string& libname,
                                    const std::string& why) VL_MT_DISABLED;
    //! Report this at an instance, if that is one of these, in place of the missing module.
    //! V3Width calls it, as it is not known before which generate branches remain.
    static void checkAbsent(const AstCell* cellp) VL_MT_DISABLED;
    //! What AstNode::encodeName or encodedName made this name from. AstNode::prettyName is only
    //! for messages: it also leaves out things like `TOP.`, which an identifier may have.
    static std::string identifier(const std::string& name);
    //! The characters that an extended identifier stands for, or any other name itself
    static std::string literal(const std::string& name);
    //! How a declaration writes a name, which the AST has in lower case
    static void addSpelling(const FileLine* flp, const std::string& name,
                            const std::string& spelling) VL_MT_DISABLED;
    //! A name that VHDL declares in a module, which may have no object there
    static void addDeclared(const std::string& module, const std::string& name,
                            const FileLine* flp, bool isLabel) VL_MT_DISABLED;
    //! A module of VHDL, with its variables whose type Verilog does not have, and what to say then
    static void addTypes(const std::string& module,
                         const std::map<std::string, std::string>& types) VL_MT_DISABLED;
    //! An input of a module of VHDL with a default, which is null if it is not known.
    //! V3PortDefault gives it to the instances in Verilog that leave the input open.
    static void addDefault(const std::string& module, AstVar* varp,
                           const std::shared_ptr<V3Number>& valuep) VL_MT_DISABLED;
    //! Whether the module is of VHDL and has such inputs
    static bool hasDefaults(const AstNodeModule* modp) VL_MT_DISABLED;
    //! Report where Verilog uses a variable whose type it does not have, by a hierarchical name
    //! or a pin. Before V3Param only for the type itself, such as $bits, as that may become a
    //! parameter.
    static void beforeParam() VL_MT_DISABLED;
    //! The same for the rest, and for the inputs that take a default that is not known
    static void afterParam() VL_MT_DISABLED;
    //! Whether the type of a reference is all that is used
    static bool isForType(const AstNode* refp) VL_MT_DISABLED;
    //! That of an instance, to be filled in
    static Boundary& boundaryOf(AstCell* cellp) VL_MT_DISABLED;
    //! Write the names that such an instance connects as the scope around it, or one further out,
    //! declares them. V3LinkDot calls this before it looks them up.
    static void findNames(AstCell* cellp, const VSymEnt* scopep) VL_MT_DISABLED;
    static void link(const std::set<AstNodeModule*>& vhdlModules) VL_MT_DISABLED;
    //! Connect a pin to a port of a component, for an instance of a Verilog module. `what` names
    //! the port in a message.
    static void bindPin(AstPin* pinp, const AstVar* portp, const std::string& what) VL_MT_DISABLED;
    //! A generic of a component that sets a parameter of a Verilog module
    struct ComponentGeneric final {
        FileLine* flp;  // Declaration of the generic
        std::string what;  // Its name for a message
        std::string name;  // Name of the parameter
        enum Kind : uint8_t { NUMBER, VECTOR, STRING, REAL } kind;  // VECTOR: of one bit or more
        int width;  // Number of bits of a vector or a string
        bool hasNul;  // A string with a NUL character
    };
    //! Remember them for an instance
    static void bindGenerics(AstCell* cellp,
                             const std::vector<ComponentGeneric>& generics) VL_MT_DISABLED;
    //! Check them against the parameters, whose types are known by now
    static void checkCell(const AstCell* cellp) VL_MT_DISABLED;
    //! Whether such a pin fits the port of the Verilog module, whose type is known by now. True
    //! for any other pin.
    static bool checkPin(const AstPin* pinp) VL_MT_DISABLED;
};

#endif  // Guard
