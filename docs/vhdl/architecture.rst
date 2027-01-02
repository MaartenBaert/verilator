.. DESCRIPTION: Verilator: VHDL frontend architecture
   SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
   SPDX-License-Identifier: CC0-1.0

==========================
VHDL frontend architecture
==========================

The VHDL frontend translates VHDL directly into the V3 AST that the rest of
Verilator consumes. No V3 AST node, pass or runtime primitive exists only for
VHDL, and the runtime library is unchanged.

Outside the frontend, file dispatch and ``V3LinkCells`` know about VHDL, and
four other files have small changes: ``V3Width`` scales a delay computed at run
time to the time unit, ``V3Number`` lets a two-state word be read from a
constant that has ``X`` bits in another word, ``V3LinkLevel`` renames a top
port that has its module's name, which a C++ class cannot have as a member, and
``V3Coalesce`` leaves an ``inout`` variable alone, as it is also driven from
outside.

The driver is ``V3VhdlParseImp::finish()``, which calls
``V3VhdlNative::emit(rootp, files)``. From there to the netlist:

.. code-block:: text

   files --> parse --> DesignLibrary --> bind --> lowerPackages --> createModules
         --> per-entity lower --> V3 AST --> V3 passes

---------------
Source layout
---------------

======================================================  ============================================
File                                                    Role
======================================================  ============================================
``src/V3VhdlParse.h``, ``.cpp``                         Frontend driver: collects design files
``src/V3VhdlNative.h``, ``.cpp``                        Frontend entry: parse, elaborate, lower
``src/V3VhdlNativeAst.h``                               The frontend's own syntax tree
``src/V3VhdlNativeLexer.cpp``                           Lexer: tokens, including VHDL literals
``src/V3VhdlNativeParse.cpp``                           Parser: design units to ``DesignLibrary``
``src/V3VhdlNativeBind.h``, ``.cpp``                    Binder: the declaration of each name, base types
``src/V3VhdlNativeStd.h``, ``.cpp``                     Declarations of the standard packages
``src/V3VhdlNativeStdTable.h``                          Their table, made by ``nodist/vhdl_std_table``
``src/V3VhdlNativeLower.h``, ``.cpp``                   Public lowering entry point
``src/V3VhdlNativeLower*.cpp``                          Ten per-construct lowering units
``src/V3VhdlNativeLowerImpl.h``                         Shared declarations of the ``Lowering`` pass
``src/V3VhdlNativeTypes.h``                             Value types shared by the lowering units
``src/V3VhdlLink.h``, ``.cpp``                          Checks the emitted AST shape (debug builds),
                                                        and the pins of Verilog modules in VHDL
======================================================  ============================================

The frontend is deliberately two trees rather than one. The parser builds a tree
that models VHDL as written -- design units, declarative parts, statements,
expressions -- and the lowering pass walks it into V3 nodes. Keeping them apart
is what lets a construct be refused with a diagnostic that names the source
before any V3 node exists, and what keeps the parser free of Verilator's
infrastructure.

------------------
The frontend's AST
------------------

``V3VhdlNativeAst.h`` declares the design units and the trees inside them.

Design units, in source order, all in one ``DesignLibrary``:

- ``EntityUnit`` -- ports, generics, and the declarative items every
  architecture of the entity sees.
- ``Architecture`` -- declarative items and concurrent statements.
- ``PackageUnit`` -- a specification or a body; ``isBody`` distinguishes them.
- ``PackageInstance`` -- ``package name is new base generic map (...)``.
- ``ConfigurationUnit`` with its ``ConfigBinding`` list -- what a configuration
  binds, checked against the architecture rather than lowered.
- ``ContextUnit`` -- the clauses of a context declaration.

Statements are ``Stmt``, concurrent statements are ``Concurrent``, and both
carry an ``Expr`` tree. An expression is a tagged node: literals, names,
``PAREN``, ``UNARY``, ``BINARY``, ``INDEX``, ``CALL``, ``SLICE``, ``ATTR``,
``QUAL``, ``SELECTED``, and the three aggregate forms.

A name with arguments parses as an ``INDEX`` whose prefix is a name. The binder makes it a ``CALL``
or a ``CONVERSION`` if that is what the prefix denotes, so the lowering need not look at it again.

------------------
Parse
------------------

``parseFile(file, library)`` runs the lexer and the parser over one file and
appends its design units to the library. Context clauses (``library``, ``use``)
are collected per design unit, so each unit carries the packages it can see.

``parseDesignFile`` dispatches on the design-unit keyword: ``entity``,
``architecture``, ``package``, ``configuration``, ``context``, plus the PSL
directives that are skipped. Every construct the frontend does not model is
refused by the lexer, parser, or lowering pass with a diagnostic naming the
construct; most refusal sites are in lowering, so most unsupported features
surface during elaboration.

The parser also carries the checks that need the source form rather than a
lowered value:

- block, generate and instance statements have a label, and a name after ``end`` repeats
  the one at the start;
- the lexer checks the basic identifier spelling of IEEE 1076-2008 15.4.2
  (leading, trailing and doubled underscores), and a declared name may not be a
  reserved word (15.10), except the words of PSL. A reserved word that the grammar itself uses -- an
  attribute name, `others` -- stays legal, so the name reader and the
  name-taking helper are separate;
- an association list is either all positional or all named (6.5.7.2), and a
  positional `open` is an unconnected actual like the named form;
- a chain of logical operators of one precedence level needs parentheses unless
  every operator is the same associative one (9.1);
- a use clause carries the one declaration it names, if any, so the lowering can
  import that declaration instead of the whole package (12.4);
- a sensitivity item may name a signal element (a selected, indexed or sliced
  name); the element designator is its own sensitivity item, so the process
  runs on that element's events and not on another element's (11.3).

-------
Binding
-------

``bindDesign`` gives each name, operator, literal, aggregate and call of the source the one
declaration that it denotes, by the rules for visibility and overloading (IEEE 1076-2008 12.3 to
12.5), and one base type. It runs once, before elaboration, over all units, also those that no
instance uses.

- ``Declaration`` is anything with a name: an object, a type, a literal, a unit, a subprogram.
  ``Expr::declp`` points to it. The operators that a type declares implicitly have one as well.
- ``TypeDef`` is a base type, and ``Expr::basep`` points to it. A subtype or an alias has that of
  its type.
- ``Region`` is a declarative region with what is directly visible in it and through use clauses.
- The declarations of the standard packages come from a table, which ``nodist/vhdl_std_table``
  makes from the VHDL source. It also has a rule for the index range of each result, see
  ``V3VhdlNativeStd.h``.

An attribute specification declares a constant ``x'name`` for each name it lists. The binder checks
their classes and expands ``all`` and ``others``. Values are not looked at, so an index out of range
in a generate that is not taken is no error.

``options`` finds the types that a part of an expression can have, from the leaves up, and
``settle`` chooses one from the context, from the root down. No choice, or more than one, is an
error that names what was found. ``rewriteCall`` puts the actuals in the order of the formals. Code
that treats a function or an operator in a special way asks which declaration was bound, never for
its name: ``callsStandard``, ``standardMark``. The lowering makes some expressions of its own,
which have to have a declaration and a type too.

The binder also notes where an index range matters, and not only the number of elements
(``Declaration::rangeUsep``): it does not for elements taken by their place, such as ``x(i)`` for
an ``i`` in ``x'range``.

``Metavalues`` tells which objects, record fields and function results may hold ``'-'``, or
``'U'``, ``'X'``, ``'W'`` or ``'Z'``. The binder tells it each value that an object, field or
result gets (``give``, ``assign``, ``pass``) where it binds that value: ``bind`` does not accept a
type that can hold a metavalue, and ``bindValue`` returns the expression to be reported.
``makeCall`` reports the actuals of every call, also of one that no name in the source stands for.
What a record holds and what its fields hold is kept apart, so a value given to a part of a formal
goes to the name of that part, and ``give`` asserts that a value is no part of what gets it.
``spread`` then follows the values from the literals until nothing changes, without looking at
conditions or at which call or instance a value comes from. A kind of expression or target that
the class does not know may hold anything, so it may say yes too often, but not no. All these
values are x bits in an ``AstConst``, and a two-state signal has none of them, so the lowering
asks this class before it matches (``lowerMatching``). For a constant with ``'-'`` it makes a mask
of the bits to compare. An x bit that this class does not know of is refused.

``RuleChecker`` then walks the bound units, as a subprogram that is never called is not lowered.
It checks what depends on the class of a declaration: the target of an assignment (10.5.2.1,
10.6.2.1), the classes of actuals (4.2.2), pure functions and ``return`` (4.3, 10.13),
declarations against bodies (4.3, 4.10), that a procedure outside a process assigns only signal
formals (10.5.2.2), and in subprograms duplicate case choices. Elaboration does not run if the
binder or this class reports an error.

-----------
Elaboration
-----------

``V3VhdlNative::emit`` is the ordered part. Order is the design:

0. **Leave out what the top does not need.** ``UnneededUnits`` follows the names in the text of each unit
   (``DesignUnit::mentions``) from the top and from the instances in Verilog, before the binder runs. The parser
   leaves what it does not support to this step, in ``DesignLibrary::unparsed``, and ``leaveUnit`` finds where the
   next unit begins. ``VerilogModules`` has read all modules that Verilog names from the library directories before,
   but one that only a component names is read later. It may need any unit, so nothing is left out then; this step and
   ``ForeignModules`` find its file with the same function, ``libraryModules``.
1. **Bind entities to architectures.** The last analyzed architecture of an
   entity is the default. A map from entity name to architecture is built once
   and shared.
2. **Elaborate packages.** ``lowerPackages`` fills a ``PackageTable``; a
   package body completes the constants its specification deferred, and a
   generic package is instantiated per binding. The table and ``SubprogramRef``
   name a package by its region from the binder. An instance in an entity or an
   architecture is elaborated with each module of that, by ``elaborateInner``,
   as soon as something asks for one of its declarations.
3. **Create one module per entity.** ``createModules`` makes the base module
   before any instance is seen, so an instance can bind to any entity.
4. **Find unconstrained ports.** An entity with a port whose index ranges come
   from the actual is only lowered for its instances, so these entities are recorded
   before lowering.
5. **Lower each entity** into its module, then remove what cannot be
   elaborated: an entity whose generics have no defaults and no binding, or
   whose unconstrained ports no instance fixes, is dropped when its
   specializations exist, and reported otherwise. The module of an instantiated
   entity with the defaults of its generics is only lowered once an instance
   uses it, or at the end if a Verilog module does or no VHDL instance names the entity
   (``Design::postponed``), as the architecture may not accept these defaults.
   An ``AstNotFoundModule`` stands for each entity that has no module of its own in the end. So names
   resolve as if the entity were there, and ``V3VhdlLink::link`` adds the reason to its instances.

The pass is one ``Lowering`` object per module, sharing a ``Design`` context:
the entity and architecture maps, the specialization cache, and the counters
that name specialized modules.

---------
Lowering
---------

``Lowering::emit`` lowers an entity and its architecture into an ``AstModule``.
Its state is what makes VHDL's declarative parts work:

======================================================  ============================================
Member                                                  Meaning
======================================================  ============================================
``m_objects``                                           Objects and literals, by declaration
``m_types``                                             Types with their ranges, by declaration
``m_subprograms``                                       Bodies of subprograms, by declaration
``m_exprTypes``                                         Subtypes of the values that were lowered
``m_moduleScope``                                       The scope of the unit's declarative part
``m_localParts``                                        The scopes of the enclosing nested parts
``m_packageScopes``                                     What the bodies of each package see
``m_loops``                                             Active loops, for ``exit`` and ``next``
``m_inlinep``                                           Values of the formals of a called subprogram
======================================================  ============================================

**Names.** A name is looked up by its declaration, first in the values of the formals and locals of
the call being lowered, and then in ``m_objects`` or in the package that declares it.
``lowerExpr`` returns null only with a diagnostic, as its caller then drops the statement: it
reports the expression itself when nothing else was reported.

**Types.** Each type is modelled as a
``VType``: ``LOGIC``, ``BIT``, ``BOOLEAN``, ``INT``, ``VECTOR``, ``ARRAY``,
``RECORD``, ``ENUM``, ``REAL``.

**Declarative parts.** ``elaborateInOrder`` takes the types, objects, aliases and subprograms of a part in the
order of the source, so that everything a declaration needs is there. Only a package
declaration may need something later: a constant whose value calls a function with its body in the
package body. ``deferConstant`` and ``deferType`` leave that constant, and what names it, to
``completeDeferred`` when the body is there.

**The type of a value.** The base type of an expression comes from the binder, and ``openType``
gives the ``VType`` for it, without ranges. At the end of ``lowerExpr``, ``noteSubtype`` adds the
index ranges and records the result for the node: those of the object for a name, those of the
operand for a conversion to an unconstrained type, and for a standard function or operator what
the rule of its declaration says (``BoundsRule``). A call of a function of the source has those of
the value it returns, and an aggregate or a literal records its own when it is lowered.
``typeOfLowered`` reads the record. A value without one is an internal error, so no code guesses
a range from the width of a node. Each call has records of its own, as a recursive body lowers
the same expressions again.

By the source of ``std_logic_1164``, ``a and b`` has the range ``1 to n``, while a netlist gives it
``n - 1 downto 0``, as it does for every standard function. The lowering follows the source.
``VType::boundsOfp`` marks such a range, and ``noteRange`` reports it with ``VHDLAUDIT`` where an
object takes it and the binder found that the code can tell.

``lowerValue`` lowers a value for a target and checks its length. The width of the
lowered value is its length, whatever expression gives it. A wrong length is an error only when
the value is assigned, so ``maybeDead`` leaves out the branches that constants may keep from
running, and the errors are collected in ``Design::lengthErrors`` until every instance is known:
an instance may be in an entity that is not part of the design.

An unconstrained type has no data type. ``constrainType`` takes the ranges it leaves open, at
any depth, from the type of an actual or a value, and ``sizeAggregateType`` from the choices and
values of an aggregate. A null array has a ``VType`` of width 0, but no node can be 0 bits wide, so
``nullArrayDType`` gives it a data type of one bit that ``typeOfDType`` recognizes, and
``lowerExpr`` replaces whatever computes such a value with the constant 0. ``valueWidth`` is the
width of a lowered value with that in mind.

**Constants.** A constant is folded at elaboration time. Integer constants go
through ``evalInt``, reals through ``evalReal``, and a constant declared in a
package specification but initialized by a subprogram whose body is in the
package body is deferred to the body's pass. One that reads a signal does not
fold: it becomes a variable set in an ``AstInitialStatic`` at its place among the
declarations.

**Scopes.** A ``ScopeSave`` holds every name table, so ``restoreScope`` changes
what all names mean at once. A subprogram body, the types and defaults of its
formals, and the designator of an alias see what is visible at their declaration,
whoever uses them: ``declaredScope`` gives that scope for a subprogram. For
one of a package it is ``packageScope``, built from empty tables out of the
package's own declarations and its ``use`` clauses, once for all calls. A
``SubprogramRef`` names the package or the package instance it came from, as the
instances of a generic package share their declarations. ``PackageInfo`` keeps
what only the body declares apart, so no ``use`` clause imports it.

**Attributes.** The parser turns ``attribute k : t`` into a subtype ``'k`` and ``attribute k of s :
signal is v`` into a constant ``s'k`` of it, and reads ``s'k`` as a name, so evaluation, use
clauses and packages treat an attribute like any constant. ``Design::readAttributes`` holds the
attributes that some expression reads. The others, such as those for a synthesis tool, only have
the type of their value checked.

**Subprograms.** ``registerSubprograms`` records each declaration with the frame or the nested
part it belongs to, and ``calledRef`` finds the one that the binder chose for a call. There are two ways to run a body, and ``lowerFunctionCall`` decides which one before
it tries. A call whose actuals are constants, or variables that ``knowsValue`` finds a value for, of
a function that ``varies`` does not tell to depend on anything else, is static: ``evaluate``
computes its value during elaboration. It holds each variable of the body as an ``EvalVar`` with a
constant, lowers one statement after the other as it gets to it, and folds what that gives. It has
no second meaning for any expression, as the lowering is the one of the statement form. Whatever it
cannot do is an error. If the call can also run as statements, ``Trying`` hides that error and the
call does; where elaboration needs the value the error is shown. The same holds for a report or a
failing assertion, which has to print once per call.

The folders ``evalInt``, ``evalReal`` and ``evalCond`` use ``evaluate`` too: ``evalCall`` gives the
formals the values that the folders find for the actuals, which are not lowered. ``m_evalResults``
keeps what each call of a pure function gave under the outermost one, so a recursion that folds an
expression before it lowers it does not double its work at each level. What is only tried must not
change anything: an ``EvalVar`` knows in which ``Speculation`` it was made, and ``evalPlace`` refuses to
change one from before the innermost.

The constant of an ``EvalVar`` can be a whole memory, so a statement that reads or sets one element must not copy it.
``lowerDesignator`` therefore lowers a name that begins with a constant or an ``EvalVar`` with a stand-in variable, which ``WholeValue``
holds. ``findPart`` finds the bits that the name selects from the stand-in, and ``readPart`` takes only these. ``EvalVar::store``
writes in place, and ``TypeProbe`` keeps the old value of only the part that changed. A whole array or record that is the actual of an
``out`` or ``inout`` formal is passed by reference.

**Large values.** An array is one vector, and the initial value of a memory one constant, which the generated C++ would have
to write out. ``V3VhdlConst``, just before ``V3Premit`` moves constants to the constant pool, replaces the assignment of a large one that comes from a VHDL file and
mostly repeats one element: the variable is filled with the element, and then gets the part that is different. In code that runs more than once it only fills with zeros, as copying a constant is faster
than filling with anything else.

**Parts of records and arrays.** A record or an array is one vector for the frontend and for nearly all passes, and every
select is one of bits. ``shapedDType`` gives each of these types a node of its own, by which ``markShapes`` finds the parts of a
variable at the end of the frontend. It stores them in ``AstVar::vhdlShapep``, a ``V3VhdlShape``. ``V3VhdlShape::applyAll``, just before
``V3Decompose``, turns that into a packed structure or array, so that ``V3Decompose`` can make a variable of each part as it does for
SystemVerilog. It is not done earlier, as some passes treat a structure in another way than a vector: ``V3Tristate`` does not combine
the assignments of one process to it. Until then ``V3Const`` does not merge selects of the variable, as it would put the
parts together again.

Every other call, and every procedure, is a copy of the body as statements, made by
``expandSubprogram``. They are pending until the statement around the call is complete, so there has
to be a ``StatementSink``. ``bindSubprogramFormals`` binds each formal to a variable with the value of
the actual, and a formal of mode ``out`` or ``inout`` is copied back at the end. ``settleCopies`` then
removes each copy that the generated statements show to be unnecessary, and ``settleResult`` the
result variable. A ``return`` is a jump to the end of the body. ``declareLocals``, ``loopRange`` and
``returnValue`` are shared by both ways. ``foldLowered`` asks for the value of an expression without
knowing whether it is static, and reports nothing. The operands of an expression in a process or a
body run in order, wherever the call is and whichever way it runs: ``orderOf`` decides this, and
``m_order`` marks an expression that calls an impure function. Every variable it reads is then
copied to a temporary where it is read, so that the pending statements have the order of the
source, and ``lowerShortCircuit`` puts those of a right operand under an ``if``, as well as one that
can stop the simulation or print something. ``skipsOperand``
says which operators have one that may not run, by the type of the declared operator. While a body is evaluated, the variables are
constants and lowering an operand computes it. So each operand is lowered once and in order, and
code that lowers one only for its type does so under a ``TypeProbe``, which undoes its effects in
both ways. The value of a name is read after its indices have run, which ``findPlace`` does there.
A form that needs copies of an expression, such as the selector in the conditions of a matching case,
marks them as ``Expr::shared``, and ``m_shared`` has the value of the first one for the others. What
is lowered without a use for its value, for the calls in it, goes through ``lowerUnseen``. With
``--debug-check``, ``CallCheck`` counts how often each call that may have an effect is lowered on one
path through a statement of the source, and any number but one is an internal error. Code that leaves
out an operand because elaboration decides that it does not run says so with ``noteSkipped``.

**Real elements.** An array or record is a packed vector, so it holds a real element as the 64
bits of its double. ``packedElementValue`` reads one through ``AstBitsToRealD``, also as a target,
and ``packRealTargets`` moves the conversion to the value of each such assignment once every unit
is lowered.

**Index types.** ``VType::indexp`` is the index type of an array where it is not an integer. The
bounds are then positions in it, which ``indexPosition`` gives for a bound, a choice or a static
index.

**Run-time bounds.** The body of a subprogram uses the bounds of its formals in slices, loops and
the declarations of its locals, but those of the actual ``v(i to i + 3)`` are not static, only
their distance is. ``takeOrigin`` therefore gives the formal bounds that count from the low one,
its origin, an expression that ``keepOrigin`` holds in a temporary where the variables in it may
change. ``indexIn`` and ``relativeRange`` subtract an origin symbolically with ``valueOf``, so an
index relative to the bounds of the formal selects a static element, and a range between two such
indexes has a static length. ``evalInt``, which everything else uses, knows no origins: a bound
that is needed as a value is lowered as the sum of its origin and its distance.

**Statements.** ``lowerStmt`` dispatches to the lowering for each form. A
process with several waits, a wait inside a compound statement or a called
procedure, or a timeout is one timed block that repeats the whole body; any
other is an activation, see below. A bare ``wait;`` reached at run time sets a flag that gates every
later activation, so the process suspends for good. A ``for`` loop whose range
folds is unrolled with the index as a compile-time constant, unless its body
waits and ``needsStatic`` finds no use of the index that has to be static. That
loop, and one whose range does not fold, becomes a runtime loop over a fresh
integer variable that the body reads and writes through the scope, with the
bound captured into a temporary at entry so the trip count cannot change. A
``wait for`` becomes an ``AstDelay``
scaled to the module's time unit, defaulting to one picosecond when the design
has no timescale. A ``wait for`` of zero is instead a toggle of a one-bit
helper variable of the process with an ``AstAssignDly``, and an
``AstEventControl`` on its change, so the process resumes once the pending
signal updates are applied; a delay only known at run time selects between the
two with an ``AstIf``.

**Delayed assignments.** ``findTimedStmts`` finds the processes that assign a signal with a delay,
in the procedures they call too. Such a process always takes the form of a process with waits, so
its body is there once, with a wait on the sensitivity list at the end. ``lowerDelayedAssign``
lowers each waveform element like any other assignment and marks the ``AstAssignDly`` it becomes
with its delay. Once the body is complete, ``lowerDrivers`` gives each signal with such a mark its
queue of pending transactions. An assignment of the process to that signal, delayed or not, becomes
a request: the value, a mask of the bits it assigns, and its time. A fork of the process applies
the requests a delta later: it deletes what a request replaces, bit by bit, where ``joinScalars``
makes the bits of an integer or an enumeration agree, and forks a wait for the new transaction,
which then drives the signal.

That update is nonblocking, so it is visible one delta after the time slot starts. For a process
that waited for the same time to see it, ``lowerDelay`` lets each ``wait for`` end with a delta
wait when ``Design::timedUpdates`` says that some file has a delay, a timeout or an attribute with
a time. The timeout of a wait is an ``AstAssignDly`` with a delay too: it delivers the number of
the wait that started it, so one that an event ended earlier is told apart.

**Signal attributes.** ``historyOf`` makes one process for each signal whose attributes are read.
It copies the signal with a nonblocking assignment on each event, so in the delta of an event, and
only then, the signal differs from its copy. ``lowerHistoryAttr`` builds the attributes from that
difference and from what the same process records; whether it runs before or after a reader does
not matter. ``emitTransactions`` adds a toggle for ``'transaction`` beside every assignment, at the
end of the module, when all of them are known.

**Choice lists.** ``choiceRange`` gives the values that a choice holds, for each statement that has
choices and for array aggregates; ``classifyChoices`` marks those that are null, with the ones that
are never selected for another reason, and an alternative of only such choices is dropped
(``deadArm``). Only ``others`` has an empty choice list. ``chosenArm`` picks the alternative where
elaboration knows the selector: a ``case`` in a function that it evaluates, and a case generate.
Only the alternative that a constant selector picks is lowered, as an ``if``
lowers only the branch that can run. Every choice list is validated
as it lowers: a value covered twice (an overlapping range is one), a second
``others`` arm, and a list without ``others`` that does not cover every value
the selector can take are reported (IEEE 1076-2008 10.9, 10.5.4). Coverage is
computed from the lowered constants: an enumeration's literals, both values of
a bit, or every combination of a bit vector up to 16 bits. A ``std_logic`` selector
needs ``others`` unless all nine values are written or its subtype is ``'0'`` to
``'1'``, and an array of it always does. ``classifyChoices`` compares the
``std_logic`` literals as written for duplicates, then drops those two states never
select.

**Concurrent statements.** ``emitConcurrent`` lowers each statement into the module. An
instantiation either drives the entity's base module or, when it binds generics or fixes
unconstrained ports, a specialization cloned per binding. Every other statement is lowered by
``emitAsProcess`` as the process it stands for (IEEE 1076-2008 11.3 to 11.6). Only an assignment
without ``select`` that is a function of what it reads is emitted as a continuous assignment at
once, and one with alternatives only if no statement before it could stop the simulation or print
something. An expression as the actual of an input port drives an implicit signal in the same way
(IEEE 1076-2008 6.5.6.3).
A conversion on the formal side of a port map drives a temporary
that a concurrent assignment converts onto the actual. ``resolveFormalPart`` finds the bits that a
formal such as ``p(1).f(3 downto 0)`` names; the actuals of the parts of an input are concatenated.
An instance of a component first gets the order and the defaults of the component
(``mapComponentAssocs``). A whole-port association compares the actual's type with the formal's
before connecting it, and an unassociated or ``open`` input takes the port's declared default.

**Processes.** ``lowerProcess`` describes a process with a sensitivity list, or with a single wait
at the start or the end of its body, as an ``Activation``: the signals that start a run, what runs
at time zero only, the body, and an ``EventTest`` for each signal whose event the body tests. A
test is made by ``eventTest`` for ``rising_edge``, ``falling_edge`` and ``'event`` of any static
signal name, wherever it is written, also in a called subprogram. It stands in the lowered body
as a variable for the event and one for the level of the signal after it. What has no
``EventTest`` to refer to is an error.

``ActivationEmitter`` then decides what the process is, by evaluating the body with the events
known to be absent or present, so that the way the source writes the tests does not matter:

- A *register*: without an event, the body only runs branches that the levels of asynchronous
  controls select, in their order of priority, and one event selects the clocked branch. It is
  emitted as an ``always`` on the edge of the clock and of the controls, in the form that V3
  implements as a register. Without controls it runs on the clock edge alone and has no ``if``.
- *Logic*: the body tests no event. It is emitted on a change of what it reads, for
  ``makeCombProcesses``. ``completeSensitivity`` always completes its list, unless it drives
  nothing, for ``process (all)``, a written list and a concurrent statement alike. A
  process that feeds itself is then a combinational loop, which settles or stops the model.
- Anything else runs on a change of what it reads, with each test computed from the value its
  signal had in the run before.

Within a run, a read of a signal gives the value from before that run, whatever the run assigned,
while a variable changes at once. The branch of an asynchronous control therefore selects
constants only if it reads no signal at all.

A process with a wait never gets a more complete list. An event of another signal after the wait
is refused. An event is a change of value: each signal is compared with ``__Vprev``, which starts
with the initial value, because V3 may also trigger a block at time zero without any change. Only a
wait for one edge, with no statement before it, is an ``always`` on that edge. What a process waits
for may have an event in the delta of its first run, before it reaches the wait. That run then sets
``__Vagain``, which resumes the process one delta later. ``V3Const`` gives a signal with a constant
driver that value from the start, and ``V3ActiveTop`` deletes the edges of a constant, for VHDL and
Verilog alike.

The body runs at time zero if that can have an effect: through ``__Vstart``, a signal of
``$unit`` whose only event is then, or through the first evaluation of the logic. The initial
value of a register is no part of that decision. An asynchronous control that is active from the
start has no edge, so a register gets a mark for each (``V3FirstChange::newResetMark``): what the
process does while the control is active becomes logic of the ``settle`` region. ``Design::processes``
records what each ``always`` became, with what it reads and drives, for the passes on the whole design.

**Combinational processes.** A change-sensitive always makes the scheduler keep the
previous value of every signal in the list and compare it in each evaluation, which
for a memory means copying all of it, and its outputs change a delta after its inputs. Once
every unit is lowered, ``makeCombProcesses`` therefore turns each process that is logic into
an ``ALWAYS_STAR`` or ``ALWAYS_LATCH`` block with blocking assignments. ``BodyVisitor`` checks the
lowered body, where calls and aliases are already resolved:

- the body only computes and assigns: no file, ``force`` or external name, and no
  variable that another process uses. Messages are allowed, see below. A ``'Z'`` is allowed, as
  ``V3Tristate`` takes an ``always @*`` for one driver like any other statement;
- every variable is assigned before it is read. An element written at a run-time index counts
  as assigned only after a default for the whole; the body of a loop that is not unrolled may
  not run at all.

A bit of a signal that is not assigned on every path makes the block a latch. A signal that the
process reads as well as drives, also through other logic, is replaced as a target by a variable,
which the end of the block copies to the signal, so that the process reads the value the signal
settles at. V3 sees such a loop, or one through several processes, as any other: it reports
``UNOPTFLAT`` where it cannot order the logic. ``CombProcesses`` leaves a process as it is where a
latch is on a combinational loop, as it could keep a value from before the loop settles, or where
another statement drives the same bits, unless ``V3Tristate`` resolves the signal. Drivers of other
bits do not matter.

Logic that stays event-driven passes a clock on after the registers in front of it have changed, so
that the registers behind it take the new data. ``checkClocks`` gives such processes to
``TimingAudit``, whose ``findLate`` does one search from the bits of all clocks backward, per
instance, and reports those that it meets as ``COMBDLY``, which is on by default. The rest of the
audit does not see this: it compares VHDL with the synthesized logic, and takes the model for the
latter.

**Timing audit.** ``auditTiming`` looks for what a VHDL simulator may show differently from the
synthesized logic, unless ``VHDLCLOCK``, ``VHDLAUDIT`` and ``VHDLUNCHECKED`` are off. It takes every block of the
elaborated design from ``Design::processes``, and reports one that is not there. It connects them
into a graph of nets, where a register is two nodes: what it does on its clock, and what its
asynchronous controls do. For each net it finds the clocks and inputs that may change it and the
delta cycles in between, which tells the registers whose data may arrive before a derived clock,
and the clocks and resets that may pulse. It also compares the initial values of the logic of a
clock or a reset, declared or the default of the type, with what that logic computes from the
initial values of its inputs, because the change from one to the other is an event that hardware
does not have. A bit that starts as ``'U'`` is left out.

An input port is connected to its actual without a delta if the source has a name there, or a
conversion of one, and otherwise gets a signal of its own (IEEE 1076-2008 6.5.6.3). ``lowerInput``
decides that from the source, since a name may be all that is left of an expression after
lowering. What an association adds to the model is recorded as such in ``Design::processes``.

The codes are only a reason to skip the audit if they are off for the whole run. A ``lint_off`` in a
file disables messages at its own lines, and those of a loop or a signal may be anywhere.

Loops are first searched by net. The nets and processes of each loop, and only those, are searched
again by bit. There ``BitFlow`` follows a process: which bits of each value come from which bits of
others, through variables, parts, conditions and loops. A loop in the code carries what one
iteration leaves to the next, both in variables and in signals. A statement that it does not know
connects all bits that it reads with all that it writes, which may give a false alarm but no miss.

``BitFlow`` also tells how strongly a driver drives each bit of a signal, by following the values
back to constants: held if it is never ``'Z'``, or released if it may be. ``auditDrivers`` reports
a bit that one driver holds and another one drives. A copy of a signal releases what that releases. An
input port is such a copy too, so a driver behind one is followed per instance.

``ActivationEmitter::noteEdges`` finds registers without one clock, and those that do not keep their
value. That a run without an edge gets to an assignment too does not mean that the edge has no part
in it: ``if rst = '1' or rising_edge(clk) then``. So ``EdgeFlow`` follows two runs of the process
side by side for each edge, with the same values and with only that edge as the difference, and
finds the assignments that only one of them does or that give another value.

``Lowering::noteOperands`` finds operands with effects on each other, in the syntax tree, as the
lowering has already put the calls in an order. ``addCall`` collects what a subprogram reads and
changes outside of itself, including by the subprograms inside of it. A call whose body it does not
find counts as one that may change anything.

**Self-assignments.** ``V3Const`` refuses a wire that drives itself, so
``removeSelfAssigns`` leaves out a concurrent ``x <= x`` that is the only driver of ``x``.

**Configuration as top.** The frontend applies the configurations to the architectures, so a
top configuration only picks the architecture of its entity, and the module of that entity
takes the configuration's name once everything is lowered.

**Metavalues in expressions.** Constants keep an ``x`` or ``z``, variables and signals do not.
``passesOn`` is the one place that says which operations hand the bits of an operand on to the
result: a selection, concatenation, extension, shift or condition. ``maskOf``, ``clearBits``,
``astHasZ`` and ``mayBeHighZ`` all use it. ``takeMetavalues`` makes of the masks of two operands
an expression that tells whether the metavalues alone set them apart, for ``identical`` and
``compareNumbers``. Where a ``'Z'`` decides, there is a warning, but not from a ``case`` or
selected assignment that also names ``'U'``, ``'X'`` or ``'W'``.

**Tristate drivers.** ``V3Tristate`` gives every statement that assigns a ``'Z'`` to a
signal an output enable. These steps make that fit VHDL:

- A variable stores 0 for ``'Z'``. ``lowerHighZVariables`` follows the ``'Z'`` constants
  through the variables; one whose value reaches a signal gets a
  mask variable, assigned along with it, that tells which bits are ``'Z'``. The signal
  assignment becomes an ``AstBufIf1`` enabled by the inverse of the mask. ``checkReads`` refuses
  any use of such a bit that does not hand it on to a signal or variable.
- ``findResolvedSignals`` finds the signals that ``V3Tristate`` resolves: those with a pull or a
  driver with a ``'Z'``, ``inout`` ports, and what a port connects to such a port of an entity.
  ``V3Tristate`` follows ports but no assignment from signal to signal, so a register that samples
  a bus is not one of them. A copy of a released signal drives 0, unless ``V3Tristate`` resolves
  both signals. It ORs the drivers, so only a pull shows the difference. ``refuseCopies`` therefore
  refuses a copy to a resolved signal if a pull reaches the source, or if the target has one and
  the source may be 0 instead of ``'Z'``, and to any other signal if something else drives the same
  bits. For a resolved signal the search does not go through registers and latches, which store 0
  or 1.
- ``dropDefaults`` removes the default of a resolved signal that has a driver, which ``V3Tristate``
  would take for one more driver, and refuses one that a register would have to start with. The
  ``inout`` ports of a top, and of an entity that Verilog instantiates, have a driver outside, and
  a Verilog module may drive all of its outputs.
- ``resolveHighZDrivers`` turns a concurrent ``'H'`` or ``'L'`` into an ``AstPull``, and lets a
  process that waits, which is an initial block, drive a signal beside a continuous assignment.
  ``refuseWeak`` refuses one that is written in any other assignment of a signal.

An ``inout`` port is a net, which has to be four-state, so ``makeInoutsFourState`` gives one of
an integer or a bit type a logic data type of the same width.

**Driver count.** Once every statement has been emitted, ``checkDrivers`` walks
the module and counts, per bit position, which statement drives each bit of a
signal whose type has no resolution function: two statements on the same bit are
reported (IEEE 1076-2008 6.4.2.3). Bit positions matter because a composite
signal's scalar subelements are separate signals, so element and record-member
writes do not collide; a static element index is folded for the comparison,
while a dynamic one conservatively covers the whole signal. `std_logic` and the
arrays built from it are resolved and exempt.

**Reports and termination.** ``report`` and ``assert`` lower to a display;
``std.env.finish`` and ``std.env.stop`` both lower to ``$finish``, by either
the full or the bare name, and a status argument is ignored: there is no
interactive mode to stop into (IEEE 1076-2008 16.5). A literal message is kept
whole as a string, whatever its characters are -- the parser does not retype it
as a bit string. Any other message is printed part by part: a part fixed at
elaboration is folded into the format, and a run-time one is a display
argument. The severity selects the display type: ``DT_INFO`` for a note,
``DT_WARNING`` and ``DT_ERROR`` for a warning and an error, which ``V3Assert``
turns into the usual time, file and line prefix, and ``DT_FATAL`` for a
failure. Only a failure ends the run: it lowers like ``$fatal``, a ``DT_FATAL``
display and a fatal ``AstStop`` at the statement. A process whose only stopper
is such a failure runs once, at time zero.

**Messages in logic.** A message is no reason to wait for events. ``BodyVisitor`` follows what it
reads, but not what it does, and the time may be read if only messages depend on that
(``drivesTime``). A variable of type ``line`` is empty again after ``writeline``, so ``clearLines``
lets a process start with an empty one if each run ends like that.

The end of the simulation is a message too, and what logic computes after it does not matter. So
``BodyVisitor`` takes no path that ends there into account, or an assertion with ``severity failure``
would turn the process into a latch.

On a combinational loop, the values have to be computed as if there were no messages. ``V3Split``
splits a process into independent parts, such that often only some of them are on the loop, or
none is, but a message that reads several parts joins them. So if the process is on a loop,
``splitMessages`` leaves it with the messages and what they read, and moves the values to a process
of their own without any message. The values that both need are computed twice. What ends the
simulation does not end the process with the values, because ``V3Split`` does not split a process
with a jump either: ``dropEnds`` leaves out the branches that do so. If a loop
may follow, they set a flag that each loop tests first, as a loop may never end with the values that
the source excludes by such an end. A concurrent statement that calls a function with a message is treated as a process.

Once a process is logic, ``guardMessages`` gives it an object of the class ``VlVhdlMessages``, in
``include/verilated_vhdl_messages.h``. A statement at the start of the process tells it that an
evaluation starts, and ``isNew`` around each message tells whether to print that. It gets the number
of the statement in the source and the arguments of the text, and keeps a hash of these for the
messages of this evaluation and of the one before. So an iteration of a loop, unrolled or not, and a
call, inlined or not, are all the same. A large argument, or one with a side effect, is computed once, into a
variable that is then both hashed and printed. The object has ``ignoreSchedWrite``, as the counters of
``V3Coverage``, so the scheduler sees no logic that depends on itself. What ends the simulation is
under such a condition too, as the program exits at a second ``$finish``. The first statement also
reads all inputs, or a message that depends on no signal, only on the time, would not be evaluated
with the process after ``V3Split``. :vlopt:`--vhdl-all-messages` only calls another function, ``isAny``, which
is always true, but no pass can see that, so the logic gets the same schedule.

**Checks at run time.** ``V3VhdlNativeLowerCheck.cpp`` has the checks of ``--runtime-check-index`` and
``--runtime-check-resize``. Where the lowering meets an index, ``checkIndex`` adds a pending statement: an ``if`` that sets a flag and stores the
values. So it runs where VHDL evaluates the expression, and what later rewrites the statements of a process, such as
``settleCopies``, takes it along. The rule is that the rest of the design is the same with and without the option, as are the messages:

- Once the statements of a process are complete, ``markChecks`` puts a comment in the place of each check. What decides the form of a process, and
  the timing audit, see only the comments. ``addRunChecks`` puts the checks back at the end of the frontend. Before that, code that asks
  whether there are pending statements has to use ``onlyChecks`` or ``afterChecks``, and ``settleCopies`` does not count what the checks read.
- A check has copies of all expressions that it reads, and never changes those of the design. ``CheckOperands::hold`` puts them into the check
  itself, as assignments to variables that are not in a module yet. ``settleOperands`` takes them out at the end: a large one is computed once, before the
  ``if``, and any other one takes the place of its variable. What only a check needs is lowered by ``lowerForCheck``. If that is not possible without
  an error or other statements, such as those of a call, there is no check. A large operand that ``forManyReads`` would put into a temporary needs no
  statement there: ``holdForCheck`` keeps it, and ``computeHeld`` makes it an operand of each check that reads it.
- The report that is a part of some values, such as that of a division by zero, is for the design only: ``dropReports`` takes it out of a check.
- What a check reads is no use in the design. ``quietFileline`` keeps it out of the coverage and of all lint warnings.
- A condition that VHDL evaluates first, but which is not a statement here, has to guard the checks after it: ``CheckGuard`` for the left operand of a
  short circuit, ``guardChecks`` for the alternatives of a concurrent assignment. There, ``guardLater`` makes a check whose result is a variable
  instead of a flag: that an alternative is not taken, and none before it. So each check reads one variable, however many alternatives there are.
- ``settleCopies`` lets a body use an actual instead of a copy of it. That moves the writes of the copy forward to the actual, and the reads of the copy
  see what the actual has by then. What the checks read does not decide whether it does so. A check that would read anything that
  is written between the value it needs and its own place is dropped, with the checks whose guard it is.
- ``V3Dfg`` has to take the processes apart as it does without the checks, or there are more ``UNOPTFLAT`` warnings. So combinational logic is the
  only one that writes the flags of its checks, and ``keepValues`` stores the values without a branch.
- A flag is reported at the end of the time step, by an ``always_postponed``. Where a process may run again because its inputs had not
  settled, ``settleChecks`` makes each run clear the flags first. The others, of edges, stay until the report.

**VHDL entities in Verilog.** ``V3LinkCells`` and ``V3LinkDot`` link by exact names, and the modules and ports
of VHDL have their folded ones. So ``VerilogModules`` writes these into the instances and binds of Verilog. It does so
before anything else looks at them, and reads the files from the library directories that ``V3LinkCells`` would read
later, so that it sees all of them. What an instance may mean besides the entity is checked at the end, by
``checkUses``, when all modules are known.
What ``.*`` or a bind connects depends on the scopes around the instance, which only ``V3LinkDot`` knows. For an instance
that ``V3VhdlLink::boundaryOf`` has marked, it calls ``V3VhdlLink::findNames`` with the scope of the instance, which writes
each name as the first scope declares it that has it in any case. ``VHDLCASE`` for the whole instance is reported there too.
``bindToAll`` tells it with ``V3VhdlLink::addDeclared`` what each module declares, as a constant or a generic has no variable
there. All of this compares names with ``V3VhdlLink::identifier``: ``AstNode::prettyName`` is for messages.
What Verilog may use of these objects depends on their type. ``VType::isInVerilog`` has the rule, also for the ports of a
component below, which are a part of these types. ``declareObject`` notes any other type in ``Design::notInVerilog``. The
references of Verilog and their variables are only linked for good after ``V3Param``, so ``V3VhdlLink::checkTypes`` reports the
uses then. What is in ``$bits`` or ``type`` may have become a number by that time, and is checked before.

**Verilog modules in VHDL.** An instance of a component that no entity has becomes an instance of a
stand-in: an empty module with the ports of the component, made by ``newForeignModule`` and listed in
``Design::foreigns``. All passes of the frontend see an ordinary instance with typed ports.
``ForeignModules`` finds the Verilog module after the elaboration, reads it from the library
directories if needed, and compares the names of ports and parameters. ``V3LinkCells`` cannot do that,
as VHDL ignores the case. At the end, ``linkForeignModules`` replaces each stand-in by the Verilog
module, adds the generics as parameters, and leaves the pins to be linked by name like those of
Verilog. Directions and widths may depend on parameters, so ``V3Width`` calls ``V3VhdlLink::checkPin``
for each pin once the port has its type. With the first pin of an instance it checks the generics against
the types of the parameters. Two passes have to know the stand-ins:

- The timing audit takes their outputs as changing from outside, like the inputs of a top.
- ``CombProcesses`` finds the processes that read their own output back, which then assign a variable
  first. For a latch, that starts with the initial value of the signal. Any input of a Verilog module may reach any of its outputs there, and any output of an
  entity that Verilog instantiates any input of such an entity.

**Generics that Verilog sets.** The entities are elaborated before ``V3Param`` knows the values of parameters.
``V3VhdlGenerics`` keeps a list of ``Variant``, each an entity with values for generics as text, and ``lowerVariants`` makes a
module for each, through the same ``bindInstanceGenerics`` as an instance in VHDL. ``bindVerilogValue`` checks a value against the
type of the generic. An instance in Verilog with ``#(...)`` or ``defparam`` has a stand-in until ``V3Param``, made by ``makeStandIns``:
a module ``<entity>__Vgenerics`` with the ports and signals of the entity, so that names link, and an untyped
parameter for each generic. ``V3Param`` then calls ``V3VhdlGenerics::choose`` for the cell, which gives it the variant with
its values, or notes it as missing.

- The types of a stand-in are not real. ``check`` refuses what would use them before ``V3Param``, and ``finish``
  makes sure that no instance of one is left.
- ``isVariant`` tells the passes in between about modules that no cell has yet: ``V3LinkDot`` links them on their own.
- The timing audit takes a variant as instantiated by any Verilog module, as it cannot know which one does.

The list comes from the file of ``--vhdl-instances``, or from copies of the process. ``findVariants`` returns in a copy, made by
``V3VhdlCopy`` with ``fork``, that goes on to the end of ``V3Param``. ``finish`` is the only place where it is
given up: if something is missing, it sends the lines to the original, which starts another copy with a longer list.
If nothing is missing, it is the real run from there on. The original only waits and passes on signals, the
exit status and the output.

- The output of a copy goes into pipes, one if stdout and stderr are the same file. The original writes it when the copy
  asks to go on, or ends in any other way than by giving up: with an error, a signal or a failed assertion. So such an
  end is reported once, as without copies.
- Errors that do not end a copy which then misses something are dropped, as the next one repeats them.
- A copy that is given up may have written dumps of the tree. The next one writes these again, with the same names. All other
  files are only written after ``V3Param``, so do not add one before that.
- A copy has only the thread that made it, so it gets a new thread pool. It cannot wait for processes of the original, such as
  that of ``--pipe-filter``.
- The entities that VHDL and the values of the first round need are elaborated before the first copy, so a design without such instances has no copies.

--------------------------
The pre-width AST contract
--------------------------

The frontend emits the V3 AST already in the shape ``V3Width`` leaves alone:
data types are canonical, no ``AstParseRef`` or ``childDTypep`` remains, and
every expression and variable has a data type. ``V3VhdlLink`` asserts this
after ``V3LinkCells`` and before ``V3Width``, on the VHDL modules only, since
a mixed design also holds SystemVerilog modules still in parse shape. The
check runs in every debug build and is compiled out of release builds.

---------------------
What it may not do
---------------------

The frontend may not add a V3 AST node, a V3 pass or a runtime primitive. Every construct is
expressed with nodes the middle end already has: ``AstAlways``, ``AstAssign``, ``AstAssignDly``,
``AstIf``, ``AstCase``, ``AstLoop`` with ``AstLoopTest``, ``AstDelay``, ``AstEventControl``,
``AstFork``, ``AstInitial``, ``AstInitialStatic``, ``AstDisplay``, ``AstStop`` and ``AstFinish``.
Where a construct has no such expression, the frontend refuses it with a diagnostic rather than
extending the middle end, and the finding is recorded instead.

Two consequences follow, and both have caused bugs worth knowing about:

- ``AstInitialStatic`` is the time-zero form and must not contain a delay; a
  timed body needs ``AstInitial``.
- ``AstNode::addNext`` requires its first node, so an empty statement list is a
  head, not a gap to be linked into.

---------------
Testing
---------------

Every construct the frontend supports is pinned by a test in ``test_regress/t``
that fails without it. The tests check themselves, in VHDL or in a C++ harness,
and invoke no external simulator; ``nodist/vhdl_cross_check.py`` compares them
with GHDL and NVC. The supported subset and its known divergences
are documented in :doc:`limitations`.
