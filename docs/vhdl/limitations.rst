.. DESCRIPTION: Verilator: VHDL supported subset and known divergences
   SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
   SPDX-License-Identifier: CC0-1.0

=============================================
VHDL supported subset and known divergences
=============================================

Verilator reads VHDL-2008 directly and lowers it to the same internal
representation as SystemVerilog. It accepts what that representation and the
runtime already express, not only what a synthesis tool accepts. It is not a VHDL simulator: the
runtime model is two-state, and constructs outside the supported subset are
refused with a diagnostic rather than silently ignored. See
:doc:`usage` for the command-line flow.

Supported subset
----------------

The subset covers entities and architectures, packages (including generic
package instantiations, deferred constants and signals declared in a package
specification), components and direct entity instantiation, constant and type
generics, logic and numeric types, records, arrays, processes and concurrent
assignments, generate statements (``for``, ``if`` and ``case``), static loops,
functions and procedures, ``std_logic_1164``, ``numeric_std``, the ``sfixed``
and ``ufixed`` types of ``fixed_pkg`` and the standard attributes.

``fixed_pkg`` supports ``sfixed`` and ``ufixed`` with static descending ranges, which need not
contain the binary point: ``+``, ``-`` and ``*`` with the package's result bounds, the
comparisons (of the matching ones only those of the order, such as ``?<``), ``maximum`` and
``minimum``, unary ``-`` and ``abs``, ``resize`` with saturate or wrap and round or truncate (the
package defaults are ``fixed_saturate`` and ``fixed_round``), ``to_sfixed``, ``to_ufixed``,
``to_slv``, ``to_signed``, ``to_unsigned`` and ``to_integer``, ``shift_left`` and ``shift_right``,
``find_leftmost`` and ``find_rightmost``, ``std_match``, and an integer or a real beside a
fixed-point operand. Division, ``mod``, ``rem``, the logical and shift operators, ``to_real`` and
the text of a fixed-point value are refused. The results and their index ranges were compared with
GHDL for every function of the package.
A real converts as the package body does, with its ``guard_bits`` (static, 3 by default),
whether it is a constant or a run-time value.

A ``real`` variable, signal or port is a double: ``+``, ``-``, ``*``, ``/``, unary ``-``, the six
comparisons, and ``real`` of an integer. ``integer`` of a real rounds to the nearest integer,
halfway cases away from zero. A real subtype's range is not checked. ``uniform`` of
``ieee.math_real`` follows the IEEE 1076.2 generator, the same sequence as GHDL. An array or
record with real elements holds the 64 bits of each double, as its waveform and the C++ interface
show.

The constants of ``ieee.math_real`` are doubles, read in constant and run-time expressions.
The functions ``sqrt``, ``exp``, ``log`` (also with a base), ``log2``, ``log10``, ``sin``,
``cos``, ``tan``, ``arcsin``, ``arccos``, ``arctan`` (also of two arguments), ``sinh``,
``cosh``, ``tanh``, ``arcsinh``, ``arccosh``, ``arctanh``, ``ceil``, ``floor``, ``round``,
``trunc``, ``sign``, ``realmax`` and ``realmin``, and the predefined ``abs`` of a real, are
supported in both. ``round`` and ``trunc`` follow the IEEE 1076.2 body, so ``round`` of the
largest double below one half is one. ``mod`` of two reals is ``x - y * floor(x / y)``; ``cbrt`` is not supported. A real raised to an integer power, ``x ** n``, is
supported; ``**`` of two reals folds only in a constant. The functions compute with the C library, which agrees with GHDL's
approximations within 1e-7 on the values tested. For a magnitude of ``2**31 - 1`` or more,
``ceil``, ``floor`` and ``round`` differ from the body, which returns its argument there.

A function call whose arguments are constant is evaluated during elaboration, unless the function
may give another value later, which an impure one may. The loops of its body run up to 1048576
iterations under one call, so a constant function can fill a memory of 1048576 words. Any other call runs as statements, a copy of the body
for each call, in a process, a concurrent statement, a port map or the value of a constant. Where
elaboration needs the value, such as in a range or a generate condition, a call that cannot be
evaluated is refused with the reason. A recursion has to end on a condition that elaboration can
evaluate, such as a length.

An enumeration subtype may carry a range, ``subtype mid is st range s1 to s3;``. Its
``'left``, ``'right``, ``'low``, ``'high``, ``'val``, ``'succ`` and ``'pred`` follow that range,
but a value outside it is not detected at run time. A ``for`` loop or a
``for generate`` may run over an enumeration type or subtype, ``bit``, ``boolean``,
``character`` or ``std_ulogic``, or over its ``'range``; the
loop parameter has that type, and the loop is unrolled like an integer one.

An array may be indexed by any discrete type, such as ``array (std_ulogic, std_ulogic) of
integer``. The literals of ``std_ulogic`` select the element that belongs to them; a run-time
value is ``'0'`` or ``'1'`` in the model and selects one of these two elements, also where VHDL
has ``'U'`` or ``'Z'``. A loop over ``std_ulogic`` in a function that is evaluated sees the
parameter as ``'0'`` or ``'1'`` too.

The attributes of a function call, ``f(x)'range``, ``'length``, ``'left`` and ``'right``, take the bounds of the
returned value. This is an extension that GHDL accepts only with ``-frelaxed``, as an attribute prefix
should be an object or a type. It is refused if the call, or one in the bounds of a slice, may have an
effect.

The attributes ``'pos``, ``'val``, ``'succ``, ``'pred``, ``'leftof`` and ``'rightof`` apply to
integer and enumeration types. The bound check of one of them on a run-time value is part of the
value, so it only runs where the value is read. ``'value`` takes a string literal or a string
constant without a based literal, and is refused for a run-time string. ``'image`` and
``to_string`` of a value that changes give a string whose length may depend on it (see "Strings
whose length depends on a value" below). ``to_string`` of a character is the character itself.

``real'image(x)`` and ``to_string(x)`` give up to 15 significant digits without trailing zeros, as
NVC does: ``2`` and ``1e-10``, where GHDL gives ``2.0`` and ``1.0e-10`` and the standard asks for
a mantissa and an exponent. ``to_string(x, digits)``, ``to_string(x, "%8.3f")`` and
``to_string(t, ns)`` are supported.

A user-defined attribute, ``attribute width of s : signal is 4;``, is read as ``s'width``. An
attribute of an overloaded subprogram, an operator, a character literal or another entity cannot be
read, nor one that is read through an alias of its object. An attribute that nothing reads is only
checked for the type of its value.

``'simple_name`` gives the name in lower case. ``'path_name`` and ``'instance_name`` are supported
for an entity that no other one instantiates, its architecture, and the signals and shared
variables they declare. All instances of another entity share one module, but have different
paths, so the attributes are refused there, and for objects of a process, block, generate, package
or subprogram.

``s'driving_value`` is the value of the signal, so it is refused for one with several drivers and
for an ``inout`` port.

An external name, ``<< signal dut.accum : std_logic_vector(7 downto 0) >>``, reads an
object of an instance, and can be forced and released. A ``constant`` external name reads a
constant declared in an architecture; a generic or a constant of an entity declarative part is
not found. The path starts at this unit, as ``dut.accum`` or ``.top.dut.accum``,
or climbs out of blocks with ``^``. Paths through an indexed generate, to a package object,
or up out of this unit are refused.

An operator may be called by its symbol, ``"+"(a, b)``, or by its expanded name,
``ieee.numeric_std."+"(a, b)``, which names the predefined operator whatever else is visible.
An index of the result, ``"not"(v)(7)``, is refused.

An impure function may change the variables of the process or the subprogram that declares it. It
runs once per call. The operands of an expression are evaluated from left to right, and the actuals
in the order of the formals; VHDL leaves both open, and other tools may differ, so :option:`VHDLAUDIT`
reports an expression whose parts have effects on each other. The right operand
of ``and``, ``or``, ``nand`` and ``nor`` on ``bit`` and ``boolean`` is only evaluated if it decides
the result. So ``i /= 0 and 100 / i > 10`` never divides by zero. The message
and the severity of an assertion are only evaluated if it fails. A function that changes a signal
or a shared variable is refused outside a process.

An entity may instantiate itself, or two entities may instantiate each other, under a generate
condition that stops the recursion. Each distinct set of generics is one specialized module, and
a chain of instances that keeps specializing the same entity 32 levels deep is refused. A cycle
with no entity outside it needs ``--top-module``, as it has no unique top.

A configuration specification in an architecture, ``for all|others|labels : comp use entity
work.comp(arch);``, selects the architecture of a component instance; a generic map, a port map,
``use configuration`` and ``use open`` in one are refused, and the entity must have the
component's name. A configuration declaration does the same for the architecture it configures,
overrides a specification, and may bind another entity, give a generic map or name
``use configuration``. Two configurations that select different architectures for one instance
are refused, and so are a port map and ``use open``. ``--top-module`` may name a configuration:
its entity and architecture are the top, and other configurations of that entity do not apply.
Every other configuration of the design applies to the architecture it configures, used or not.

The choices of a ``case`` statement, a selected assignment or a case generate may be ranges, subtype
names or ``'range`` attributes, of any width on an integer: a range of a few values is expanded
to one case item per value, and a wider one lowers the statement to comparisons. A null range holds
no value, so an alternative with nothing else is left out. A range as a choice of ``case?`` or on a
``std_logic`` selector is refused. A selector that is a function call counts as one of the base
type, so the choices for an enumeration subtype that it returns need an ``others``. A
selected assignment, ``with sel select x <= ...`` or ``x := ...``, is a case statement with one
assignment per arm (IEEE 1076-2008 10.5.4, 10.6.4). An aggregate target may name the elements of a
record; choices that are array indexes are refused.

The selector may be a string. A choice that is not as long as a string selector is an error, also
in a statement or a call that never runs; for an unconstrained formal, each call is checked with
the length of its actual. A string whose length depends on a value matches no choice of another
length, where VHDL has an error when the statement runs.

An ``unaffected`` waveform holds its target. A bare ``x <= unaffected;`` never assigns ``x``. An
``unaffected`` alternative of a concurrent selected assignment holds the target while that
alternative is selected, as a latch.

Library clauses, ``work`` as the default library, case-insensitive name lookup,
source locations in diagnostics, and ``.vhd``/``.vhdl`` extension detection are
supported. ``--top-module`` selects the top entity, also one in another library than ``work``
if ``-work`` with that library is the last option for a library.

``-G<name>=<value>`` gives a generic of the top a value: a literal of its type, such as ``-Gwidth=8``,
``-Gratio=-2.5``, ``-Gdelay=2ns``, ``-Gfast=true``, ``-Ginit=1010`` or ``-Gmode=idle``. The quotes of a string, a
vector and a character may be left out, but ``x"5A"`` needs them. The name may be written as in
the source, in lower case or in upper case. A value outside the subtype of the generic is an error, and so is a name
that the top does not have. A top with a generic that has neither a default nor a value is refused.
``-G`` is also refused for a top that the design instantiates too, as in a recursion.
A generic of a composite type other than a vector or a string, and a generic that is a type or a
subprogram, do not get a value from ``-G``.

With ``--top-module``, a design unit is only checked and elaborated if the top needs it: if its name
is anywhere in the text of the top, or of a unit that the top needs, or if a Verilog module
instantiates it. So a file with models for simulation next to the design does not matter. Syntax errors are
reported in every unit, but not behind the first construct that is not supported in one that is not needed: the
parser goes on with the next unit. Without ``--top-module`` every unit is needed.
This includes the Verilog modules that are only found in a library directory. Nothing else takes the place of an entity
that a Verilog module cannot instantiate because of its ports.
A Verilog ``bind`` to an entity applies to all its instances, whatever their generics and architecture; one to an entity
without instances does nothing, as for a Verilog module.

The words that VHDL-2008 reserves only for PSL, such as ``default``, ``sequence``, ``property`` and
``cover``, are accepted as names, as in code of before 2008. What follows such a word tells whether it begins a
directive of PSL. ``std_logic_vector`` is a
subtype of ``std_ulogic_vector``, as it is since VHDL-2008, so a unit cannot declare the same function for both.

A context clause applies to one design unit and to that entity's architectures,
as in a VHDL analyzer. The IEEE library's predefined contexts
``ieee.ieee_std_context`` (``std_logic_1164`` and ``numeric_std``) and
``ieee.ieee_bit_context`` (``numeric_bit``) are recognized (IEEE 1076-2008 16.8).
The names of a package, one of the IEEE library included, are visible only where a
``library`` and a ``use`` clause, a use clause naming that one declaration, or a
selected name such as ``ieee.std_logic_1164.std_logic`` makes them so. A second entity
in a file therefore needs its own context clause. A use clause of a package that is
neither predefined nor among the files, such as one of a vendor library, is an error,
also if nothing is used from the package.

A name that is not declared, not visible or used before its declaration, and one that is
declared twice in a region, is reported in all code, including a generate that is not
taken and a subprogram that is never called. These errors come after the others: they are
reported once a design has no other error.

Mixed-language designs are partially supported: SystemVerilog may instantiate a VHDL entity,
and VHDL a SystemVerilog module, in one invocation and in any nesting. A VHDL hierarchy can also be
built as a ``--lib-create`` library and instantiated from SystemVerilog. No types or packages cross that boundary.

VHDL instantiates a SystemVerilog module through a component declaration, not with ``entity
work.name``. A component stands for a module if no entity has its name:

- Its ports have the types that SystemVerilog can connect to an entity too: ``std_logic``, ``std_ulogic``,
  ``bit``, or vectors of these with static bounds, such as ``unsigned`` or ``bit_vector``, integer types, which
  have 32 bits whatever their range, ``boolean``, which has one, and ``real``, but not for an ``inout`` port.
  Enumerations, records, arrays of vectors and physical types are refused.
- Its generics set the parameters of the same name. An integer type or ``boolean`` (1 or 0) gives a number
  without a width, ``real`` a real, and ``string`` a string literal. ``std_logic``, ``std_ulogic``, ``bit`` and
  vectors of these, also without a range, give exactly their bits, the leftmost one first; the value is signed
  if the type is ``signed``. Their number of bits has to be that of the parameter, if it declares a type or a
  range. A string may be shorter, as in Verilog, but one with a NUL character is refused for a parameter
  of type ``string``, which cannot hold it. A value with ``'U'``, ``'X'``, ``'Z'``, ``'W'`` or ``'-'``
  is refused, and so are generics of other types. A parameter that the component does not declare keeps its
  default.
- If the module or two of its ports differ only in case from another, an extended identifier such as
  ``\Name\`` chooses one. A module that is in several libraries is refused.
- A module that no file on the command line has is looked for in the directories of :vlopt:`-y`, in the
  files with the name as VHDL writes it and with that name in lower case, each with the extensions of
  ``+libext``. For ``LibLeaf`` these are :file:`LibLeaf.v` and :file:`libleaf.v`, for example, but not
  :file:`LIBLEAF.v`. If both exist and have different modules, the name is ambiguous.
- Each port has the direction and the number of bits that the module has; the bounds do not matter. ``real``
  needs ``real`` there. A
  port that only one of the two has is an error, but a missing output is the warning
  :option:`PINMISSING`, and a missing input with a default is accepted.

SystemVerilog sets the generics of an entity with ``#(...)`` or ``defparam``, see :ref:`vhdl_generics`. An instance
without these has the defaults, which then have to fit the architecture. That is also so for an instance in a module that
nothing uses or in a generate branch that is not built, which is not known yet at that point.

SystemVerilog reaches ports, and signals and variables of the architecture, with the pins of an instance, in a
``bind``, and by hierarchical names such as ``u.count``. Only these types are the same in both languages:

- ``std_logic``, ``std_ulogic`` and ``bit``, and vectors of these such as ``unsigned``, with the index range of the
  declaration.
- ``boolean``, as one bit that is 1 for ``true``.
- Integer types, also with a range, as a signed number of 32 bits. A value from SystemVerilog is not
  compared with the range.
- ``real``.

An input that an instance in SystemVerilog leaves open, also with ``.name()`` or because ``.*`` finds no name for it, has its
default of VHDL. An input without a default is the warning :option:`PINMISSING`, or an error with ``.*``. A default without a
known value of the type, such as one of another length with these generics, is an error if an instance needs it.
A ``'U'``, ``'X'``, ``'W'`` or ``'-'`` in a default is 0, as in other values.

Any other type, such as a record, an array of vectors, an array type of the design with bits as elements, an enumeration,
``character``, ``string`` or ``time``, is an error where SystemVerilog uses the object, also in ``$bits``. Connect a
signal of one of the types above to it. An object that SystemVerilog does not use may have any type. A port without
elements, such as ``std_logic_vector(-1 downto 0)``, has to be left open.

An instance, or a ``bind`` to an entity, finds the names of the other language in any case, also with ``.*``:

- The warning :option:`VHDLCASE` tells which ones are not written as they are declared.
- ``.*`` looks in the scopes that SystemVerilog has around the instance, from the innermost one on, and takes the
  first one that has the name in any case. A name that is only visible through ``import pkg::*`` comes after those
  that the same scope declares.
- A ``bind`` to an entity finds the names of the architecture of each instance, so what another architecture declares
  does not matter. It connects ports, and signals and variables of the architecture. Any other name that the entity
  or the architecture declares, such as a constant, a generic or an alias, is an error.
- In a path, such as ``pkg::name[1]`` or ``instance.name``, this is only for the first name and for those in an index.
  If the architecture has the first name as a label, it has to be that of an instance. A path through a block, a generate or a
  process is an error, also if there is an instance of that name further out.
- The iterator of an array method, as in ``a.sum(x) with (x)``, hides all other things with exactly that name. ``randomize() with``
  is an error in such a ``bind``.
- A type parameter that a ``bind`` to an entity sets finds the port or signal of VHDL with the name of the type, if there is one, which is an error.
- A path in a ``bind`` to an entity cannot start with the name of that entity, and the instance of a ``bind`` cannot have the
  name of something that the architecture declares, in any case. Both are errors.
- An extended identifier of VHDL has to match exactly, by its text without the backslashes: ``\Ext-Q\`` is
  ``\Ext-Q`` in SystemVerilog, and ``\Ext\`` is ``Ext`` but not ``ext``.
- A name that fits two modules, two ports, two signals of one scope, or an entity and a module is an error, also if
  one of them has exactly that name. In VHDL, ``entity work.name`` or a configuration chooses the entity, and an extended identifier a module.
  In SystemVerilog, one of the two needs another name. A module in a library directory only counts if its file is read
  for something else, as such a file is only looked for if nothing else has the name.
- In the model, waveforms and hierarchical names, a name of VHDL is in lower case, or an extended identifier as written.

The audits of VHDL do not follow signals through SystemVerilog. They take what a module drives as
something that may change at any time, so a clock that depends on another one there is not reported
as derived, and ``COMBDLY`` does not tell if a process that waits for events is part of such a clock.
A latch in VHDL whose input depends on its own output through SystemVerilog is evaluated as logic.

.. _vhdl_generics:

Generics that SystemVerilog sets
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

``#(...)`` and ``defparam`` set the generics of a VHDL entity by name, in any case, or by position. A
generic that they do not set, or that has ``.name()``, keeps its default. The value may be any constant
expression, also of parameters and genvars. The type of the generic decides what it may be:

- An integer type, such as ``natural``, takes a number that is in the range of the subtype. A number with a
  width, such as ``8'hff``, is 255, or -1 if it is signed.
- ``real`` takes a finite real number, or an integer that it can hold exactly.
- ``boolean``, ``std_logic``, ``std_ulogic`` and ``bit`` take 0 or 1, of any width.
- A vector of ``std_logic``, ``std_ulogic`` or ``bit`` with a range, such as ``signed(7 downto 0)``, takes a
  value with its number of bits, of which the first one is the leftmost one. A number without a width has to fit,
  as a signed number if the type is ``signed``, but any one fits 32 bits, and ``'0`` and ``'1`` fill it. The range may depend on
  other generics.
- ``string`` takes a string literal, or a parameter or an expression of type ``string``. Without that type a string
  is a number in SystemVerilog, such as ``{"a", "b"}``, and that is refused.

A value of any other kind, or one that does not fit or is not in the range of the subtype, is an error, and so is one with ``x`` or ``z``. Nothing is
converted or cut off, unlike for a parameter of a module, as other tools do not agree on that.

These are not supported, and give an error:

- Generics of enumeration types other than those above, such as ``character``, physical types such as ``time``, records and other arrays,
  vectors without a range, and generics that are types or subprograms. They may be there if SystemVerilog leaves
  them out and they have a default.
- An entity with a port with a mode view, or, as without generics, with a port without a range.
- The size or type of something in such an instance, such as ``$bits(u.q)`` or ``type(u.q)``. It would have to be
  known before the generics are. Declare a parameter for the size, and use it in both places.
- Hierarchical names of generics, and of what is below a block, a generate statement or an instance in the entity.
  Only those of ports, and of signals and variables of the declarative part of its architecture work, such as
  ``u.count``.
- Names in a module below such an entity that go up past it, such as that of an instance next to the entity. Those that
  start at a top work.
- A design in which an entity and a module instantiate each other with new generics on every level, without an end. This is found
  at 100 levels.

Verilator elaborates VHDL before it knows the parameters of SystemVerilog. So it first runs only as far as is needed
to see which entities it misses, and starts again with these. A second round is enough unless such an entity contains
SystemVerilog that sets generics again. The
rounds are copies of the process, and nothing is shown or left of one that missed something. An error that ends Verilator also ends
the rounds, so an error in the values or in the entities that a later round adds is only reported once the first ones are fixed.

The option :vlopt:`--vhdl-instances` gives the entities and generics in a file instead, and then there are no copies.
:vlopt:`--vhdl-instances-output` writes that file. Use it on Windows, and with ``--gdb``, where a debugger otherwise
only sees the process that waits::

    verilator --vhdl-instances-output instances.txt ...
    verilator --vhdl-instances instances.txt --gdb ...

Model divergences
-----------------

Value model
~~~~~~~~~~~

``std_logic`` is collapsed at elaboration because the runtime is two-state:
``'0'``/``'L'`` become 0, ``'1'``/``'H'`` become 1, and ``'X'``/``'U'``/``'W'``/
``'-'`` become X in constants but 0 or 1 at run time. A ``'Z'`` constant is
preserved for a tristate driver and resolves to 0 elsewhere. There is no
nine-state resolution: two enabled drivers with different values resolve to 1,
where VHDL produces ``'X'``. A concurrent assignment of only ``'H'`` and ``'L'`` is
a pull, which any other driver overrides. Written in any other assignment of a signal, under a
condition, in a process or beside other values, they are refused: assign ``'Z'`` there and add a
pull. Everywhere else ``'H'`` is ``'1'`` and ``'L'`` is ``'0'``, as after ``to_x01``, which is
wrong if such a value, of a constant or a variable, drives a signal along with another driver.

A ``'-'`` in an operand of ``std_match``, ``?=``, ``?/=`` or in a choice of ``case?`` matches
anything if elaboration knows where it is: in a literal, a constant, a generic, an element, field or
slice of one of these, also with an index that is only known at run time, a parameter that is given
such a value, and a part of a concatenation or aggregate. This operand is the pattern, and the other
one is data. A signal or variable cannot hold ``'-'``: one that is assigned to it is an ordinary
don't-care, 0 or 1. So matching two operands is refused if neither is a pattern and one may be given
a ``'-'`` somewhere, as a pattern would be lost there. So is comparing such an object with ``'-'`` by
``=`` or ``/=``, or by a choice of a plain ``case``. The objects of one record type are not told
apart in this, nor are the calls of a function. The same holds for the result of a function that
depends on run-time values.

``?<``, ``?<=``, ``?>`` and ``?>=`` with a ``'-'`` in a constant are refused. A ``'U'``, ``'X'``
or ``'W'``, and a ``'Z'``, in an operand of ``std_match`` or in a choice of ``case?`` matches
nothing but a ``'-'``; one in an operand of ``?=`` or ``?/=``, which give ``'X'`` for it, is
refused. So is a pattern that may also have one of these: the frontend does not distinguish them
from a ``'-'`` in a constant. An example is a function that makes a pattern from a string and
returns ``'X'`` for a character that it does not know, even if no string has one, or a pattern
that is read from a file.

A ``case`` choice of ``'U'``, ``'X'``, ``'W'``, ``'Z'`` or ``'-'`` is never selected (one with
``'-'`` is refused for a selector that may be given it), and neither is ``'L'`` or ``'H'`` where
the statement also names the ``'0'`` or ``'1'`` it reads as, so a signal driven ``'L'`` takes the
``'0'`` alternative. A selector that is a constant with a metavalue or a ``'Z'``, or one of such a
pair, is refused. A case generate and a function that elaboration evaluates take the alternative
of such a value as written.

A variable or a function result that is ``'Z'`` releases the signal it is assigned to, bit by bit.
Its ``'Z'`` is lost, and the signal driven to 0, when the value is rotated. A variable or a
function result that may be ``'Z'`` can only be given to signals and other variables: any other use
of the bits concerned, as in a condition, an operator or ``to_string``, is refused, as a variable
has two states. The order of the assignments does not matter for this, so a second variable helps
where one is used for two purposes.

Nothing equals ``'Z'``, as in synthesized logic, which has no such value to compare with:
``s = 'Z'`` is false, ``s /= 'Z'`` is true and a choice ``'Z'`` is never selected, also where
``s`` is released. A simulator of nine values can give another result, so there is a warning,
``CMPCONST``, except in a ``case`` or selected assignment that also names ``'U'``, ``'X'`` or
``'W'``, as a conversion function does. Two values that elaboration knows are compared as written,
except that a ``'U'``, ``'X'``, ``'W'`` and ``'-'`` are one value. If one is not known, a ``'Z'``
that is known makes them different, and so does another metavalue that is known in only one of
them. An ``unsigned`` or ``signed`` with a metavalue that is known is equal to nothing, and
neither smaller nor larger, as in ``numeric_std``; one in a rotated value is not noticed. ``<``,
``<=``, ``>`` and ``>=`` of a ``std_logic`` or ``std_logic_vector`` with a known metavalue are
refused. A released signal reads as ``'0'``, or as its pull.

A signal that copies one that may be ``'Z'``, as in ``bus <= a``, is ``'Z'`` in VHDL while that one
is released. Here it may drive ``'0'`` then, which gives way to every other driver but not to a
pull. If the signal has a driver with a ``'Z'`` of its own or a pull, or is an ``inout`` port or
connected to one, such a copy is refused if the value of a pull may reach its source, and if the
signal has a pull unless it copies a signal of the same kind directly, as in ``pad <= internal``. A
register or latch stores ``'0'`` or ``'1'``, so what it drives is no such copy. A copy through
``to_x01`` drives ``'0'`` or ``'1'`` like a buffer, and is accepted. Any other signal must have no
second driver of the same bits. The search takes all instances of an entity together, and a pull on
one bit counts for the whole signal. A pull in Verilog is not seen, neither above an ``inout`` port
nor on an output of a Verilog module, such as an ``output tri1``. A copy that VHDL releases under a
condition, as in ``pad <= r when en = '1' else 'Z'``, then drives nothing while only the pull drives
``r``.

The default of a signal or port is the initial value of each of its drivers (IEEE 1076-2008
14.7.3), not one more driver. For a signal that is driven with ``'Z'`` or has a pull, and for an
``inout`` port, a driver without a clock replaces it at once, so it has no effect. A register, a
latch or a process that waits would start with it. That is refused, except for ``'Z'``, and for
``'0'`` if the signal has no pull, as a released signal reads as ``'0'``. A signal that nothing
drives keeps its default, also behind a port, but a default other than ``'0'`` or ``'Z'`` is
refused if only some of its bits have a driver. The ``inout`` ports of an entity that Verilog
instantiates count as driven, like those of a top entity. An ``out`` or ``inout`` port with a
default of ``'H'`` or ``'L'``, or of a constant with such a value, that nothing in its entity
drives is a pull in VHDL. It is refused: assign the port ``'H'`` or ``'L'``. This is not noticed if
the constant takes the value from an index or another expression. All of this is about such signals
only: a register that samples a bus is an ordinary register with an ordinary default.
A process with a sensitivity list that drives such a signal and is more than logic runs once for
its start and the events of the first delta cycle together, which a report or a counter in it can
show.

An integer, enumeration or real object with no initializer starts at ``T'left`` (IEEE
1076-2008 6.4.2.3 and 6.4.2.4): ``integer`` at -2147483648, ``integer range 3 to 9`` at 3. The
same holds for each such element of an array or record, an ``out`` port and an ``out`` variable
parameter. ``std_logic`` and its vectors start at 0 by default, where VHDL starts them at
``'U'``. An index is not checked, so one that still holds ``integer'left`` stops a VHDL
simulation, while the model reads or writes some element of the array, or none.

A subprogram called with a slice such as ``v(i to i + 3)``, where ``i`` is a signal or a
variable, sees the bounds the slice has at run time, so ``s(2)``, ``s(k)`` and ``s'left`` of
its formal give what VHDL gives. The length of the slice has to be static.

The length of ``v(j downto i)`` is static when the bounds differ by the same number whatever the
signals and variables hold. The values that variables were assigned earlier in the same process or
subprogram count for this, as sums of values that are not known: after ``j := i + 3;`` the slice has 4
elements. After an ``if``, ``case`` or loop that may write ``i`` or ``j``, that is no longer known.

A subtype declared in a subprogram may have bounds that are only known at run time, if the
distance between them is static. ``integer range 0 to n`` is refused there. The returns of a function
may have different bounds, but only one length unless they are strings. Where they also have
different directions, the bounds of the result can be used in an assignment, but not read, also
not a ``'low`` and ``'high`` in which the returns agree. Such an integer subtype as the element of an array or
record that needs a default value, and such a subtype of a physical, real or enumeration type, are
refused.

The length of a slice may depend on a signal or variable only in an assignment, as its target or
as its whole value, ``v(n downto 0) := w(n downto 0)``, in a process or a subprogram.
That both sides have the same length is not checked there. A bound that calls a function with
effects counts as one that is not static.

A signal that a concurrent assignment or an instance drives gets its first value when the model
settles. A process that reads it at time zero, before any ``wait``, may read 0 instead of
``T'left``.

The matching operators ``?=`` and ``?/=`` on two ``std_logic`` character literals fold from
the table of IEEE 1076-2008 9.2.3, so ``'1' ?= 'W'`` is ``'X'``. At run time they compare the
collapsed values, so an operand that is ``'X'``, ``'U'``, ``'W'`` or ``'Z'`` gives 0 or 1
where VHDL gives ``'X'``. A scalar constant ``'Z'`` gives ``'X'`` there too.

Verilator's reset randomization applies as for SystemVerilog. With
:vlopt:`--x-initial` ``unique``, its default, running the model with
``+verilator+rand+reset+2`` starts vectors and ``std_logic`` signals that have
no initializer at random values, chosen by ``+verilator+seed+<value>``, which
exposes a missing reset. An object with an explicit initializer keeps it, and
so does a part of an object whose ``T'left`` is not 0. ``integer`` objects are
not randomized; an enumeration, or an array or record element, whose ``T'left``
is encoded as 0 is.

Signals, variables and scheduling
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

The model has the timing of the synthesized logic, not that of delta cycles. A process is a
register, a latch or combinational logic if it can be synthesized as one:

- A register samples what its inputs had before the clock edge, also if its clock passes a
  concurrent assignment, a port map or a combinational process. A gated or copied clock
  therefore has no delay. An input of the top that changes in the same evaluation as the
  clock already has its new value, as in SystemVerilog.
- Combinational logic and latches change together with their inputs.
- A sensitivity list is completed with the signals the process reads outside of its clock
  edges, as synthesis does. A process that feeds itself, such as one that counts its own runs,
  is a combinational loop, and stops the model with ``DIDNOTCONVERGE`` unless it settles. A test
  bench has to count events after a ``wait``. The list of a process that drives nothing and
  only reports is kept. What a process waits for is what its ``wait`` statements name.
- What logic gives a clock at time zero is no edge, also if it differs from the declared initial
  value, as in ``signal nclk : std_logic := '0'`` with ``nclk <= not clk`` and ``clk`` at ``'0'``. A VHDL
  simulator has an edge there, synthesized logic does not. ``VHDLCLOCK`` reports it.
- A signal with a constant driver has that value from the start, whatever its initial value, so
  a clock tied to a constant never has an edge. A ``wait`` on a vector is the exception: if it
  has a constant driver, the wait may resume once at time zero.
- A process whose only edge test encloses its whole body runs on that edge alone. An
  asynchronous control runs the branch that it selects, and never the clocked one.

``process(all)`` infers sensitivity from the signals read by the lowered body, including the
subprograms it calls (IEEE 1076-2008 11.3). A process with ``wait`` statements, delays or
files, as in a test bench, is simulated as written, and its nonblocking updates are visible
after a delta. The order of independent processes in one delta is not guaranteed to match
another simulator. ``postponed`` on a process or an assertion is accepted and ignored: the
statement runs with the others, not at the end of the time step.

The warnings :option:`VHDLSENS`, :option:`VHDLCLOCK` and :option:`VHDLAUDIT` report code whose
VHDL simulation may differ from the synthesized logic, or that synthesis tools may each read in
another way. They are enabled by default. :option:`VHDLUNCHECKED` reports waits, delays and other
code for test benches, and what the search for the others leaves out, and is disabled by default.
``-- verilator lint_off CODE`` and ``-- verilator lint_on CODE`` in a VHDL file disable a warning
for the lines in between.

These cases have no warning:

- A memory with two ports on two clocks, where one port writes the word that the other one uses in
  the same time step.
- The order of two calls of impure functions that only affect each other by a file or a report.
- A register that needs edges of two clocks at the same instant and also has asynchronous controls.

:option:`VHDLAUDIT` also reports some good code, for which ``lint_off`` is meant: parts of an
expression that use different fields of one record or different elements of one array, ports of a
memory that always use different addresses, and logic that passes from one bit to another of a
signal of more than 4096 bits.

Logic has no delay, whatever it drives, so a register behind a gated clock samples what the
registers in front had before the edge. A process that is more than logic, such as one that writes
to a file, keeps a variable or is a latch on a combinational loop, runs on events, and what
it drives changes after the registers do. If a clock passes such a process, :option:`COMBDLY`
reports it, by default: move the clock to a process or an assignment of its own. The search takes
all that a statement reads for all that it drives, so it also reports data that an assignment of a
whole vector or record copies along with a clock.

``wait for 0 ns`` is a delta cycle: the process resumes after the signal updates
that are due (IEEE 1076-2008 14.7.5.3), so after ``s <= 7; wait for 0 ns;`` it
reads 7. The same holds for a delay computed at run time while it is zero. A
register clocked by such an update changes one delta later, as in VHDL.
Combinational logic does not take a delta of its own: with a concurrent
``w <= s + 1``, ``w`` is already 8 when the process resumes, where VHDL shows it
after one more ``wait for 0 ns``. A ``force`` and a ``release`` apply at once, not a
delta later. A nonzero delay that rounds to zero at the time precision, such as
``1 fs`` at the default 1 ps, is not a delta: the process resumes before the
updates.

In a design with a delayed assignment or a timeout, every ``wait for`` ends one delta later than
the time slot starts, along with the updates that are due then, so a process sees the signals that
change at the very time it waited for, such as a clock (14.7.5.3). SystemVerilog code around the
design that waits for the same time runs a delta before.

A concurrent assignment or assertion that reads ``now``, ``'last_event`` or ``'last_active`` is
lowered as a process, which runs on the events of the signals it reads and not as time goes on.

A shared variable of a type that is not protected, as VHDL-93 allows and memory
inference uses, is accepted in an entity, architecture or block, although
VHDL-2008 requires a protected type (IEEE 1076-2008 6.4.2.4).

A signal declared in a package specification is one signal that every unit using
the package reads and drives, through a use clause, an alias or a qualified name.
An unresolved one may have one driver across the design; an entity that is
instantiated more than once and drives it from one process is counted once. A
signal in a package body is refused.

Integers, ranges and packing
~~~~~~~~~~~~~~~~~~~~~~~~~~~~

``integer`` is 32-bit signed, with ``natural`` and ``positive`` as subtypes.
Subtype bounds are checked statically; runtime range violations are not
detected, except for an index or a slice with :vlopt:`--runtime-check-index`. Enumeration encoding follows declaration order.

An array or a record is one vector, with the first element or field in the high bits. Where the
design only uses its elements and fields, and copies of it, the model has a variable for each of
them, as for a packed structure of SystemVerilog. It stays one vector if it is public, if an index
is only known at run time, as in a memory, or if an expression or a sensitivity list uses all of
it. Then the cost of the model grows with its width. :vlopt:`--decompose-threshold` keeps small ones
whole, which is faster in some designs, and :vlopt:`-fno-decompose-vhdl` all of them. The names of
the separate variables, such as ``r__DOT__count``, are not part of the interface of the model.

Waveform tracing
~~~~~~~~~~~~~~~~

Tracing with :vlopt:`--trace-vcd`, :vlopt:`--trace-fst` and the other trace
formats keeps the design hierarchy and the VHDL signal names, but the types
are those of the packed model. An enumeration signal appears as its integer
encoding, in declaration order, without the literal names, in FST as well as
VCD. A record signal appears as one vector with the fields concatenated, the
first declared field in the high bits, and :vlopt:`--trace-structs` does not
split it into fields. An array is one vector in the same way.

Code that is not for synthesis
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Comments such as ``-- synthesis translate_off`` mean nothing, as in a VHDL simulator, unless
:vlopt:`--vhdl-skip-translate-off` is used. So what RTL files have between them is simulated:

- Supported: ``assert`` and ``report`` with any text that the sections below describe, checks with ``now``,
  ``'stable`` and ``'last_event``, variables that count or add up, writing to files, loading a memory from
  a file, and constants that differ between simulation and synthesis. In a process with a clock edge they
  do not change when its registers load.
- Checks for ``'U'`` or ``'X'``, such as ``assert not is_x(s)``, never fail, as the model has two states.
- A report or an assertion in combinational logic prints only what is new (see :ref:`vhdl_messages`).
- ``wait``, ``after`` and other delays work with :vlopt:`--timing`, but the order of events at the same
  time may differ from that of a VHDL simulator (see the timing model above).
- Access and protected types are refused.

Assertions and reports
~~~~~~~~~~~~~~~~~~~~~~

``assert`` and ``report`` are accepted. Static assertions may be evaluated during elaboration. A
report always lowers to a display. A message built from ``&`` prints each part's text: literals,
``'image`` of an integer, an enumeration value, a character, a control character such as ``HT``,
or a Boolean, and any part whose characters are fixed at elaboration, such as a string constant or
generic, a character constant, a slice of a string constant and a call of a function of constants
returning a string. A part whose text is only known at run time, such as a string variable or
signal, a character or a call of a function returning a string, prints its text too, and the
decimal digits of an integer's ``to_string`` do as well, and ``true`` or ``false`` for a
Boolean's. The literal of an enumeration's ``to_string`` is printed unless the type has character
literals. A ``std_logic`` or a vector of it that is constant at elaboration prints its ``'Z'``
elements as ``Z``, and ``'X'``, ``'U'``, ``'W'`` and ``'-'`` all as ``X``; ``'L'`` and ``'H'``
print as ``0`` and ``1``. A signal or variable has only 0 and 1 to print, so one that VHDL holds
at ``'Z'`` or ``'L'`` prints ``0``, with no diagnostic: whether it can be ``'Z'`` there is not
known at elaboration. This holds for ``to_string``, ``to_hstring``, ``to_ostring``, ``'image`` and
``write`` alike. The severity may be any expression, evaluated only when the statement prints. It
picks the printed prefix: a note is ``-Info``, a warning ``%Warning`` and an error ``%Error``,
each with the time, file and line, as for a SystemVerilog ``$info``, ``$warning`` and ``$error``.
An error does not stop the run, as a VHDL implementation continues after it. A report or failing
assertion of ``severity failure`` stops the run there like ``$fatal``, so the simulation exits
with a non-zero status. ``std.env.finish`` and ``std.env.stop`` both end the run with status zero;
a status argument is ignored.

A function that is evaluated because elaboration needs its value, such as one that gives a constant
its value, prints nothing: its reports, its assertions and the lines it writes are dropped. In a
process or a concurrent statement, a call of constants prints what it reports.

.. _vhdl_messages:

Messages in combinational logic
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

A process without a clock is logic, and a message in it changes nothing about that: a ``report``,
an assertion, or a line written to the standard output. How often logic is evaluated depends on
the model. So it prints a message only when that is new: when the statement is reached and was not in
the evaluation before, or when its text is another one. Each process of each instance does so for
its own messages. If several iterations of a loop, or several calls of a subprogram, give the same
text in one evaluation, it appears once.

With :vlopt:`--vhdl-all-messages`, a message appears in each evaluation that reaches it, so about
every cycle while its condition holds, and maybe several times at the same time. Values and
waveforms are the same with and without the option.

The log differs from that of other simulators in both cases, as a process runs there when one of
its inputs changes. By default, a message is missing here if that repeats it. In both cases, a
message may come from values that change again in the same time step, as in other simulators, but
these need not be the same values. A text with ``now`` is new each time.

The end of the simulation, by ``severity failure`` or ``std.env.finish``, comes the first time that
it is reached. What logic computes in that last time step has no meaning. A process with a clock or
a ``wait``, or that writes to a file, prints each time that it runs, and so does one that is not
logic for another reason, such as a variable that counts.

Strings whose length depends on a value
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

The length of ``integer'image(n)`` depends on ``n``, and so does that of what is made of it with
``&`` or ``minimum``, and the result of a function that returns strings of different lengths. Such
a string gets the longest length that the types allow, which is 11 characters for an ``integer``.
The characters come first, and the places that are not used hold NUL. It can be printed, compared,
indexed, be the selector of a ``case`` statement, be the value of a constant without bounds of its own, and go to and from subprograms. ``s'length``,
``s'right`` and ``s'high`` are of the actual text, never of the longest one. Limits:

- Such a string should hold no NULs of its own: one at the end, as in ``integer'image(n) & NUL``,
  makes it look shorter, and others are not printed. In a string of fixed length NUL is a character
  like any other.
- Where a length has to be known at elaboration, it is refused: ``string(1 to s'length)``,
  ``for i in s'range`` (``for i in 1 to s'length`` works), ``(1 to 20 - s'length => ' ')``, and a
  slice such as ``s(2 to s'length)``. ``buf(1 to s'length) := s`` works for a variable ``buf`` of
  fixed length.
- Whatever has a fixed length cannot take such a string, also if the lengths would match whenever
  it runs: a variable, a signal, a port, a generic, an element of an array or a record. A port
  without bounds cannot either.
- The longest length is that of the base type, as an integer may be outside its subtype when the
  model runs: ``digit'image(d)`` has room for 11 characters, and is a string of varying length.
- If a function returns strings with different left bounds, ``'left``, ``'right`` and indexes of its
  result are refused. What ``&`` makes of it has bounds again.
- An index behind the last character reads NUL, or is reported with
  :vlopt:`--runtime-check-index`.

Text output and files
~~~~~~~~~~~~~~~~~~~~~

``std.textio`` works in a process, and in a procedure it calls. A ``line`` variable is a run-time
string and a ``text`` file declared in the process or the architecture is the descriptor of an open
file. ``write(f, "text")`` of a file or ``output`` writes the string without ending a line.
``write(l, v)`` appends the text ``std.textio`` prints for ``v``: an integer, a ``time``, a
``character``, a ``string``, a ``boolean`` (printed ``true`` or ``false``), a ``bit`` or
``std_logic`` (its value) or a ``bit_vector`` or ``std_logic_vector`` (its bits). The ``justified``
and ``field`` arguments are supported for everything but a bit or a vector. A string that is made with ``&``,
``'image`` and ``to_string`` prints as in a report message. ``writeline`` prints a
line to ``output`` or to a file and empties it, ``tee`` also prints it to ``output``, and
``deallocate`` of a line empties it. ``justify`` is not supported. ``swrite`` is ``write`` of a
string, and ``hwrite`` and ``owrite`` append what ``to_hstring`` and ``to_ostring`` give.

``file f : text open read_mode is "name";``, ``file_open(f, "name", mode)`` with
``read_mode``, ``write_mode`` or ``append_mode``, ``file_close``, ``readline`` and
``endfile`` read and write real files, relative to the directory the model runs in.
``file_open`` may have a status, which becomes ``open_ok``, ``name_error``, or ``status_error`` if the file
is open already. Without one, a file that cannot be opened ends the run with a message that names it, and so does ``readline`` at the end of a file.

``read`` takes an integer, a ``boolean``, a ``character``, a ``string``, a ``bit``, a ``std_logic`` or a
vector from the front of a line, and ``hread``, ``oread`` and ``bread`` take a vector, of which the
digits may have more bits than the vector if these are zero, or copies of the sign for ``signed``. A ``std_logic`` other than ``1`` and ``H``
reads as 0. A ``good`` argument tells if there was such a value. Without one, a line that has none is an
error: for ``std_logic`` and its vectors the run goes on with zeros, and for other types it ends.
``l'length``, ``l'range`` and the other bounds of a line can be read, and so can one
character ``l(i)``. A file may be a subprogram parameter. ``l.all``, an assignment to a part of a line, ``sread``,
a file declared in a package, and ``read`` of a real, of a ``time`` or into a value
whose width is known only at run time are refused. A ``std_logic`` value other than ``'0'`` and
``'1'`` prints as in a report message (see above).

A function may read a file to give a signal, a variable or a constant its value, which is the usual way to
load a memory::

  impure function load(name : string) return mem_t is
    file f : text open read_mode is name;
    variable l : line;
    variable r : mem_t := (others => (others => '0'));
  begin
    for i in mem_t'range loop
      exit when endfile(f);
      readline(f, l);
      hread(l, r(i));
    end loop;
    return r;
  end function;

  signal ram : mem_t := load("program.hex");

It runs when the model starts, before any process, and not when Verilator reads the design. So one model can run many programs without
a new build, and the file is looked for in the directory in which the model runs. Such a
function can do what a process can do without waiting. What elaboration needs, such as the bounds of a type or the condition of
a generate statement, cannot depend on a file and is refused.

Timing
~~~~~~

A process with ``wait`` statements lowers to one timed block that repeats its body, also when a
``wait`` is inside an ``if``, ``case`` or loop, or inside a procedure the process calls.
``wait for`` is a delay, or a delta when it is zero, ``wait on`` and ``wait until`` are an event control,
and a bare ``wait;`` suspends the process for good. A ``wait until c for t`` or ``wait on s for t``
also resumes when its timeout is over. A ``wait`` is sensitive to an element or a slice alone,
``wait on v(0)``, and without ``on`` to the longest static prefix of each signal name in its
condition (IEEE 1076-2008 10.2). A concurrent call of a procedure that waits is a process of its
own (11.4). A ``while`` or bare ``loop`` in a process body runs at run time, with ``exit`` and
``next``, and its condition is tested before each iteration.

A signal assignment may have delays anywhere: ``after`` with one or more waveform elements,
``transport``, and ``reject t inertial``, in a process, a procedure, or a concurrent simple,
conditional or selected assignment. Each driver keeps its pending transactions, and an assignment
deletes the ones that IEEE 1076-2008 10.5.2.2 names, for each scalar element of an array or a
record on its own. NVC keeps or deletes those of an array or a record together. A ``'Z'`` may be
driven with a delay when the assigned expression itself has it; the delayed assignment of a
variable that may be ``'Z'`` is refused, and so is one to an external name.

These need a timing build such as ``--binary``. All delays keep their absolute VHDL time whatever
:vlopt:`--timescale` says, and may be computed at run time, such as ``wait for n * 10 ns`` with
``n`` a signal. A negative one ends the run with an error. Every assignment with a delay costs a
request in a queue and a fork, some hundred nanoseconds: a design of nothing but 32 registers
with ``after 1 ns`` ran 10 to 20 times slower than without the delays.

A physical type such as ``time`` may be the type of any object, element, port, generic or
parameter. A value is a 64-bit signed count of the primary unit, a femtosecond for ``time``, so a
time is between -9223 and 9223 seconds; overflow is not detected. ``now`` has the time precision of
the model, 1 ps by default, and a delay rounds to it. Beyond 9 seconds, ``now`` and the product or
quotient of a time and a ``real`` are no longer exact to a femtosecond, as they are computed with
doubles. ``time'image`` and ``to_string`` give femtoseconds, and ``write`` of a time takes any unit
but ``min`` and ``hr``.

The attributes ``'delayed``, ``'stable``, ``'last_event`` and ``'last_value`` apply to a signal or
a static part of one. ``'transaction``, ``'active``, ``'quiet`` and ``'last_active`` need the
transactions that leave the value alone. Only a nonblocking assignment can be seen making one: a
continuous assignment, a port or an instance gives V3 nothing but the new value. They are therefore
refused unless processes of the same architecture, or assignments with a delay, are all that drives
the signal, and for a part of a signal. A signal that a concurrent assignment without a delay
drives changes together with its inputs (see above), so a process that runs on the event of an
input sees the event of such a signal at once: ``w'stable`` is false there, where VHDL gives true
in this delta and false in the next one.

In a process with several ``wait`` statements, or with a delayed assignment, ``x'event`` is refused
where a test of it can follow, with no other wait between, a wait that does not determine it: a
nonzero ``wait for``, unless the process has other waits and something in the design has a delay
or a timeout, or a wait that is not sensitive to ``x``. ``rising_edge`` and ``falling_edge``
there follow the same rules.

Inout and tristate
~~~~~~~~~~~~~~~~~~

A top-level ``inout`` with :vlopt:`--pins-inout-enables` is exposed as an input
plus ``name__en`` and ``name__out``; use this when an external driver exists.
Without it the port is one two-state field: the testbench writes the externally
resolved value and reads inside the design see that value. There is no
IEEE 1164-1993 resolution and no guaranteed OR of an external and an internal
driver. ``V3Tristate`` combines output enables only.

An ``inout`` port of type ``real`` is refused, as ``V3Width`` takes no real net. The signal
connected to an ``inout`` port of an integer or enumeration type keeps its own initial value until
the port is first driven, where VHDL gives it the default of the port, such as ``integer'left``.

Not supported
-------------

These constructs are refused with a diagnostic: access and protected types, the
``textio`` forms listed above as refused; runtime ``'value`` and string
parsing; the
floating-point package ``float_pkg``; user-defined resolution functions;
allocators; ``linkage`` ports, ``disconnect`` and ``guarded`` signals; and
embedded other-language source. VHDL-2019 is outside the baseline except for
mode views of a record (see below). ``to_integer`` of a value outside the range of
``integer`` gives its low 32 bits, where a VHDL simulator stops with an error.

A null array, such as a ``std_logic_vector(n - 1 downto 0)`` with ``n = 0`` or a slice
``v(1 downto 2)``, has no elements and may be used wherever another array may: as an object, a
port, an element of an array or record, an operand and an actual. In a waveform and
in the C++ interface it has one bit, whose value means nothing. A null ``unsigned`` or ``signed`` compares like in
numeric_std, which gives false for ``=``, but without its warning. A slice whose range is null for
some values of a signal or variable only is refused where its length is not static.

The index ranges that the type of a port, a constant or a subprogram parameter leaves open, also
those of the elements of an array or record, are those of its actual or value. A formal that
names a part of an unconstrained element of a port, ``p.f(0) => x``, is refused, as is an
``open`` part of such a port.

These are parsed and then refused: a resolution function in a subtype
indication (only ``resolved`` on ``std_ulogic`` is known), ``open`` as the actual of a
subprogram parameter, a block generic that is not an integer, a block port that is not associated
with a whole signal, a generic subprogram, a generic package parameter, a
package declared in a package, an incomplete type declaration and an allocator.
A package declared in an architecture, other than an instantiation of a generic
package, is refused as well.

A block header may declare integer generics, each with a generic map actual or a default, and
ports. A block port is the signal its actual names. A port whose subtype has a written range, or
names a constrained subtype, must have the length and the index range of its actual, and is refused
otherwise. An unconstrained port takes the bounds of its actual. Port modes are not enforced inside
a block, so a block may assign to an ``in`` port.

A sequential signal assignment may ``force`` a value onto a signal and ``release`` it
again, ``s <= force '1';`` and ``s <= release;``. The forced value is the signal's value
until the release, which returns the signal to the value its drivers give it, including a
driver that wrote while the signal was forced (IEEE 1076-2008 10.5.2.1).
``force out`` and ``release out`` do the same, as the two-state model has one value per signal. The
concurrent forms and a force with a condition are not supported.

Mode views
----------

A port may be declared ``p : view v``, ``p : view v of rec_t``,
``p : view v'converse`` or ``p : view (v) of array_type``, where ``v`` is a
``view v of rec_t is ... end view`` declared in a package, or an alias of one or of
its ``'converse``. An element of a view may itself be a view (``r : view w``,
``w'converse``) or an array of views (``r : view (w)``). The element modes are
``in``, ``out`` and ``buffer``, which is an ``out`` whose converse is an ``in``.
An association of the whole port or of one element in an instance
port map is split into one association per leaf of the view. Verilator does not
check that the design only drives the ``out`` elements and only reads the ``in`` ones.

These are refused with an ``Unsupported:`` diagnostic: an ``inout`` element, a
``linkage`` element, an element with an unconstrained type, a
view with a constraint, a view on a signal or a subprogram parameter, an
association of part of a view port. A port finds only a view declared in a
package.

Known limitations
-----------------

- Dynamic-index driver counts and ``std_logic_vector`` ``MULTIDRIVEN``
  diagnostics are still imprecise.
- ``std_logic_signed`` and ``std_logic_unsigned`` treat a ``std_logic_vector`` as a
  number in ``+``, ``-``, ``*``, unary ``-``, ``abs`` and the comparisons, and ``+`` and
  ``-`` also take a ``std_logic``. ``numeric_std_unsigned`` does the same for
  ``+``, ``-`` and the comparisons, and its ``to_integer``, ``to_stdlogicvector``,
  ``to_stdulogicvector`` and their ``to_slv``/``to_sulv`` aliases take a
  ``std_logic_vector`` or a natural.
- PSL is skipped rather than checked, with the warning :option:`SPECIFYIGN` at each statement of it. That includes an
  assertion with something that only PSL has. In one, the operators and functions of PSL, as in ``never (`` or
  ``rose (``, count as that, unless the name is selected, or used in the unit before it. So
  ``prev(0)`` or a call of a function ``stable`` in an assertion is read as PSL, wherever else the name is declared,
  such as in the entity or a package, as GHDL does for VHDL-2008. The warning tells it; select the name, or give it another one.
- A value that elaboration knows is checked against the range of its subtype if a generic, a constant, or the
  initial value of a signal or a variable of a scalar type gets it. In a subprogram that a process calls, it is
  an error of the simulation that gets there. Other values are not checked, such as those of elements,
  assignments and qualified expressions, and neither are the values of ``std_logic`` other than the levels.
- The type of an alias in a package may not depend on a function of that package, which its body completes.
- The length of a value is checked against its target when the module is elaborated, for every
  assignment that may run: one under a condition over signals that never holds is refused too,
  where a simulator fails only when it runs.
- The integer type of an array index is not recorded, so an index, a loop parameter and ``a'low`` fit
  every integer type, and the argument of a function of the IEEE packages may be of any.
- Not every rule of the language is checked, so some illegal VHDL is accepted: a ``case?``
  statement on ``std_logic`` that leaves out metavalues, a ``case?`` statement
  on a string, a choice that is not locally static or, unless the selector of a ``case`` is a
  string, not as long as the selector, and an attribute of a scalar object such as ``count'high``
  (legal only since VHDL-2019). Of the choices only a generic written in one is known not to be
  locally static. Also accepted: a choice outside the subtype of the selector, a ``case`` in a subprogram that leaves out values its constant
  selector does not take, an alias of a constrained subtype indication, a signal assignment in a
  function, a component with the name of a port of its entity, and a port default with the wrong
  number of elements. A slice against the direction of its array
  is reported for a signal or variable, but not in a subprogram, for a constant, or in an
  entity with a port or a generic whose index range is that of the actual: the direction may
  be another one there, with the slice in a branch that does not run. Code that is
  not elaborated, such as a generate that is not taken, a subprogram that is never called or
  a branch of a function that no call reaches, is checked for its syntax, its names and its types,
  but not for values, such as an index out of range, nor for what is not supported.
- Which library a design unit is in is not modelled, as library names can come from a
  libmap even for a VHDL ``work`` file in a mixed run. A library clause of any name is
  accepted, and ``use lib.p.all`` finds the package ``p`` whatever library it was read into.
- Some legal constructs are rejected as ``BLKANDNBLK`` or ``ASSIGNIN``.
- An external name whose path goes through a block label is not found: the frontend flattens
  blocks into their module and does not map such a path, so ``V3LinkDot`` finds no scope.
- A subprogram generic of a package that is left to its ``is <>`` or named default is refused.
- A file is read when the model starts, so the bounds of a type, a generate condition and a generic
  cannot depend on one.
- A process that is neither logic nor a register, or a latch on a combinational loop (see
  :doc:`architecture`), keeps the previous value of each signal it is sensitive to and compares
  it in every evaluation, all of a memory included. Each change that such a process makes to its
  own input takes an iteration, up to ``--converge-limit``. A few hundred of them, or one that reads a
  large memory, simulate slowly. ``--stats`` counts the processes made combinational.
- The default value of an input port of the top entity is not applied: the port is 0 until the C++
  code around the model writes it.
- An object or a value has at most 268435456 (2**28) bits, as a vector in Verilog, for example 8M words of 32 bits. A
  larger one is refused. A larger type is accepted as long as nothing has it.
- The initial value of a large memory costs little if most elements have the same value, as in
  ``(others => (others => '0'))``, also with a program at the start or the end. A memory whose words have different values, from a function or from an aggregate, is written
  in the generated C++, 12 characters for each 32 bits: 1M words take about 10 s and 1 GB in Verilator, and 13 MB of C++ that the C++
  compiler reads in about 5 s. One that is read from a file has no such cost. Each place that reads a large constant with an index known only at run time takes
  another copy of it in Verilator, about 16 MB for 1M words. Where elaboration evaluates a call, a procedure sets one
  element of an array that it gets as ``inout`` without copying the array, but a function copies each array that it gets.
- Some whole-core elaborations can exhaust memory.

Outside the frontend
--------------------

These need a change in a pass behind the frontend, or in the runtime. The frontend refuses the
construct, or the model differs as said.

- The value model has two states, so there is no ``'X'`` from two drivers, no ``'U'`` before the
  first assignment, and only output enables in ``V3Tristate`` (see `Value model`_).
- The scheduler settles combinational logic without a delta of its own, applies a ``force`` or a
  ``release`` at once, and has no region for ``postponed`` (see `Signals, variables and
  scheduling`_).
- A continuous assignment, a port or an instance reports only a new value to an event control, not
  the transaction that made it, so ``'transaction``, ``'active``, ``'quiet`` and ``'last_active``
  are refused for a signal that one of them drives.
- ``V3Width`` takes no net of type ``real``, so an ``inout`` port of that type is refused.
- A concurrent ``x <= x;`` beside another driver of ``x`` is refused by ``V3Const``, which
  reports a wire that drives itself. Alone it is left out.
- ``V3Delayed`` is quadratic in initial blocks that hold nonblocking assignments, which many
  processes with latches produce.
- Verilation time also grows with the square of the number of arms in one
  ``case`` statement, or of ``elsif`` alternatives in one chain, in ``V3Const``
  and ``V3Case``. SystemVerilog shows the same growth with the same shapes.
- A top-level ``inout`` read back inside the design depends on a change outside
  the frontend: ``V3Coalesce`` merges an inout with its internal driver, so a
  value driven from outside is lost (``t_tri_inout_top``, a SystemVerilog test,
  fails the same way upstream). This branch keeps inout variables out of
  ``V3Coalesce``; that change needs an upstream fix before the frontend can rely
  on it.
