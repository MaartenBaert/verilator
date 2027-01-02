<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder -->
<!-- SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# What Attila changes relative to hun/verilator

Attila started from [hun/verilator](https://github.com/hun/verilator), branch `vhdl-native-frontend`, at commit
`3e67d1e2d` (2026-12-26). This page is for people who know that code. It describes the main changes of the
architecture and the reasons. `docs/vhdl/architecture.rst` describes the result.

What has stayed is the foundation: a frontend with a lexer, parser and syntax tree of its own, which lowers VHDL into the
existing AST of Verilator without new nodes or changes to the runtime library; specialization of entities per binding; one
command and one set of messages for both languages; and a large set of tests, nearly all of which still run here. We
looked at the alternatives first, and this structure is why we chose this fork.

## A different goal

Most changes follow from one decision. hun's fork follows the VHDL standard as far as two states allow, including much of
its delta cycles. Attila is meant for regression runs of synthesizable designs, so it follows the **synthesized logic**:

- If simulation and synthesis differ, synthesis is right, and a warning tells where they can differ.
- If the hardware meaning is not clear, the code is refused or gets a warning.

This is a choice and not a correction. It gives up some fidelity for test benches, and code that relies on delta cycles
behaves differently here.

## 1. One timing model, and one path for all processes

| hun | Attila |
|---|---|
| A process runs on a change of the signals in its list, with a copy of the body in an `AstInitialStatic` for time zero. Several forms of clocked processes are recognized. | `lowerProcess` describes each process as an `Activation`. `ActivationEmitter` evaluates the body with and without an event, and decides from that if it is a register, logic, or something else. How the source writes the edge does not matter. |
| A process becomes combinational only if that cannot be noticed: its list is complete, and its output reaches no clock, latch or other event. | All logic becomes `always_comb` or a latch, also if it is a clock, drives a bus, or has an incomplete list. |
| Concurrent statements have their own lowering. | They are lowered as the process that they stand for, as the standard defines them. |
| `--vhdl-comb-inputs` allows more optimization if inputs do not change together with a clock. | Not needed, removed. |

A **timing audit** (`TimingAudit` in `V3VhdlNativeLowerProcess.cpp`) then looks at the graph of all registers and clocks in the
elaborated design, and reports what a VHDL simulator or another synthesis tool may show differently: `VHDLSENS`, `VHDLCLOCK`, `VHDLAUDIT`. It is on by
default, except for waits, delays and time (`VHDLUNCHECKED`). It may give false alarms, but should not miss anything. On 23 entities of open-source projects it gives one message, which is right.

## 2. Names and types are decided once, before elaboration

This is the largest change. In hun's fork, the lowering finds out what a name means and which type an expression has where it needs
to know, from the lowered value or from the text (`actualType`, `valueConforms`, `operatorConforms`). Where the type cannot be told,
the code is accepted. `NameCheck` checks the visibility of names separately, afterwards.

Attila has a **binder** (`V3VhdlNativeBind`) between the parser and the elaboration, which works as in a compiler:

- Each name, operator, literal and call is bound to one declaration, by the visibility rules of VHDL.
- Each expression gets one base type. Overloads are resolved with the types of the operands and of the context.
- The standard packages are declarations like any others, in a table that `nodist/vhdl_std_table` generates. A function of
  the user called `max`, or an `"+"` of the user, is therefore never taken for the predefined one.

The lowering only reads the result. This replaced `NameCheck`, `ScopeEvent`, `valueConforms` and `operatorConforms`, and with them a class of errors:
the sign of a concatenation, slices of one element, or overloads that differ only in the type of the result.

## 3. Calls of subprograms

hun's fork inlines a pure function by binding the formals to the *expressions* of the actuals and folding the body, and
expands other calls as statements. An actual could be evaluated again after the body had changed a variable in it, and a function with many branches could take
exponential time.

Attila evaluates each actual once, in the order of the source, and lowers each statement of the body once. There are two ways to run a
body, with the same lowering of its expressions: `evaluate` for what elaboration needs to know (constants, ranges, generate conditions),
and `expandSubprogram` for statements in the model. `--debug-check` counts that each call is lowered exactly once.

## 4. Bounds that are known only at run time

In a slice such as `x(q+3 downto q)`, the width is static and the position is not. Both versions keep the position as an origin plus an offset. In
hun's fork the origin is a large placeholder number, and what is known about a variable could be used after it had changed. In Attila the origin is
an expression, kept in a temporary where a variable in it may change. Bounds are subtracted symbolically, which only serves to prove that a width is static.

Array bounds and subtypes are recorded for each lowered value (`noteSubtype`), and are part of the key of a specialized entity.
One function, `choiceRange`, says which values a choice holds, for each statement with choices and for aggregates.

## 5. Buses and metavalues

- Comparing with `'Z'`, `'X'` and the like is false, as in synthesis, with a warning. hun's fork supports a comparison with `'Z'`
  through the output enable; Attila has dropped that.
- `V3Tristate` gives a copy of a released signal the value 0. It is an error here if that could give a wrong value, and so is a default that
  has no meaning for a signal with several drivers.

## 6. Which units and declarations are used

- With `--top-module`, units that the top does not need are left out (`UnneededUnits`), so they may have unsupported code. That is a guess from the names in the text. An entity that is left
  out keeps its name as a placeholder, so that a wrong guess is an error and nothing else can take its place.
- Each declarative part is elaborated in the order of the source. hun's fork registers the types and constants first, and tries again what needs a later one.
- `-G` sets generics of the top.
- PSL is skipped in both. Attila gives a warning for each statement.

## 7. Verilog modules in VHDL

VHDL can instantiate a Verilog module through a component declaration, and both languages can nest in any order. The frontend works with an empty stand-in for the module
and replaces it at the end. A component that does not fit the module is an error. `docs/vhdl/limitations.rst` lists what is supported.

## 8. Outside the frontend

Changes of files that belong to Verilator, against the official commit that each version contains (`git diff --numstat --diff-filter=M`):

| | Lines | Files |
|---|---|---|
| hun, `3e67d1e2d` | +206 -50 | 11 |
| Attila | +432 -114 | 35 |

Added for Verilog, in files of their own:

- `V3LintRace`: the warnings `SENSMISSING`, `SENSINIT` and `BLKSEQRACE` about code on which tools disagree. `MULTIDRIVENPROC` is on by default.
- `V3FirstChange`: an `always @(list)` block that stays event-driven runs at the start, unless its list has values from the start. A register with an asynchronous reset
  that is active from the start has its reset value there. `V3SchedStart` adds that to the logic that settles at the start.

For both languages, a clock has no edge at the start, neither rising nor falling (`V3SchedTrigger`). The first evaluation of a hierarchical block or a library sees its clocks and resets too (`V3ProtectLib`).

Records and arrays of VHDL get their parts just before `V3Decompose` (`V3VhdlShape`), which then makes a variable of each, as it does for a packed structure of Verilog. Designs with large records run up to 1.5 times
as fast. `--decompose-threshold` keeps small ones whole, for both languages, and `-fno-decompose-vhdl` all those of VHDL.

The other changes are mostly small fixes of errors that ordinary Verilog runs into. Some of them have been sent to the official project.

## Results on the same tests

These tables of small cases were run on both versions. We wrote them while we changed the part concerned, often from an error that we had found,
so they show what was changed and **not** how good either version is on ordinary code. On four real projects of our own, hun's fork gave the same outputs as GHDL in all
197 configurations, apart from `'U'`, with two small fixes.

| Cases | hun: other result | hun: refused | Attila |
|---|---|---|---|
| 168 forms of processes, against the synthesized logic | 51 | 8 | all as expected |
| 3,063 lists of choices, many with null ranges | 158 | 1,742 | all as expected |
| 17 designs with a shared bus, 2 of which should be refused | 3 | 0 | all as expected |

Most of the 51 are the difference in goal: a process that reads what it drives, or an incomplete sensitivity list, does in hun's fork what a VHDL simulator does. Others are
errors by any rule, such as a concurrent assignment with a clock edge and an asynchronous reset, or an edge in a concurrent procedure call. Most of the refused choices are
null ranges and `'range` as a choice, which are rare. Attila also accepts an element of a vector or record as a clock, `rising_edge(c(0))`.

## What is not better, or not done

- The frontend has grown, from about 37,600 to 44,200 lines, of which 2,400 are the generated table.
- More code is refused, on purpose.
- Attila has not been run on the corpus of open-source projects that hun's fork is tested with. It has been run on 13 others, against GHDL.

## Working together

The changes build on each other, so most cannot be taken over one at a time; the binder and the
subprogram calls come closest to being independent of the timing model. The tests can be used without the rest. The scripts that make the
comparisons with GHDL are in a repository that is not public yet, and can be shared.
