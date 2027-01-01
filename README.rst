..
   SPDX-FileCopyrightText: 2003-2026 Wilson Snyder
   SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

==========================================
Attila: Verilator with a VHDL frontend
==========================================

Attila is an experimental fork of `Verilator <https://verilator.org>`_ that also
reads VHDL-2008:

.. code-block:: bash

   verilator --cc --exe --build -j 0 counter.vhdl sim_main.cpp
   ./obj_dir/Vcounter

It needs no GHDL and no translation to Verilog. After the frontend, a VHDL design
goes through the same passes as a Verilog design, and gives the same kind of C++
model.

It is based on `hun/verilator <https://github.com/hun/verilator>`_, branch
``vhdl-native-frontend``, whose author designed and wrote the native frontend.
`CHANGES-FROM-HUN.md <CHANGES-FROM-HUN.md>`_ describes what is different here.

**This is not the official Verilator, and its maintainers do not support it.** For
Verilog alone, use https://github.com/verilator/verilator.

Goal
====

A fast, free simulator for regression runs of VHDL and mixed-language designs, with
a commercial simulator for signoff. That leads to these choices:

- **VHDL behaves like the synthesized logic**, not like in a VHDL simulator. Delta
  cycles do not matter: a clock that passes through an assignment is not late, and an
  incomplete sensitivity list changes nothing. The warnings ``VHDLSENS``,
  ``VHDLCLOCK`` and ``VHDLAUDIT`` report where a VHDL simulator or another synthesis
  tool may show something else. They are on by default. Where the code is meant so, put
  ``-- verilator lint_off VHDLAUDIT`` before it, and ``lint_on`` after it.
- **Right or refused.** VHDL without a clear meaning in hardware should get a message,
  not a guess.
- **Two states.** There is no ``'U'`` or ``'X'``; a signal without an initial value
  starts at 0. ``'Z'``, ``'H'`` and ``'L'`` work for buses.
- **Verilog is simulated as by the official Verilator**, with a few small fixes, and
  more warnings about code on which tools disagree: ``SENSMISSING``, ``SENSINIT``,
  ``BLKSEQRACE`` and ``MULTIDRIVENPROC`` are on by default. One difference is
  deliberate: an ``always @(list)`` block that stays event-driven also runs at the
  start, as with four states, unless everything in its list has a value from the
  start.

Status
======

Experimental. Options, messages and the supported subset can change.

- The outputs were compared with GHDL for 197 configurations of the entities of four
  VHDL projects, for 23 entities of 13 open-source projects, among them the processors
  microwatt, neorv32, potato and T80 and the video encoder hardh264, for several
  thousand small generated cases, and for random designs. No known difference is left in them that is an error of Attila. There will
  be others: check a design against a VHDL simulator before you rely on it.
- Nearly all code of the frontend, here as in the fork it is based on, was written by
  AI coding agents under the direction of the authors of the forks. In this fork, each
  change was reviewed by a second model and tested against GHDL.

A clock has no edge at time zero, neither rising nor falling, whether it gets its first value
from logic or from an ``initial`` block. A register with an asynchronous reset that is active
from the start has its reset value from the start. Both hold for VHDL and Verilog, and
differ from the official Verilator.

Known errors, which give **no message**:

- The default ``'H'`` of an ``inout`` port is ignored if nothing in the entity drives
  the port, and the default is an element of a constant vector.

Other limits:

- VHDL instantiates a Verilog module through a component declaration, whose ports are ``std_logic``, ``bit``,
  vectors of these, integers, ``boolean`` or ``real``, and whose generics are numbers, booleans, strings, or logic
  values and vectors.
- Verilog instantiates a VHDL entity, also with generics, but only simple types cross the boundary.
- There are no range checks at run time.
- An object has at most 2**28 bits. Large constants with many different words, such as a ROM of 1M words, and
  some large designs take much memory to compile.

`docs/vhdl/limitations.rst <docs/vhdl/limitations.rst>`_ has the supported subset and
all known limits.

Build
=====

As the official Verilator, with the same requirements
(`docs/guide/install.rst <docs/guide/install.rst>`_):

.. code-block:: bash

   git clone --branch attila https://github.com/MaartenBaert/verilator.git
   cd verilator
   autoconf && ./configure && make -j8

The program is still called ``verilator``; ``verilator --version`` ends with
``(Attila)``. It can be used from this directory without installing it:

.. code-block:: bash

   export VERILATOR_ROOT=$PWD
   $VERILATOR_ROOT/bin/verilator --version

`docs/vhdl/usage.rst <docs/vhdl/usage.rst>`_ has complete examples, also with both
languages. Files that end in ``.vhd`` or ``.vhdl`` are read as VHDL; for others there is
``--language vhdl``. ``-GNAME=VALUE`` sets a generic of the top. With ``--top-module``, the
files may contain other entities that Attila does not support, such as models for simulation.

The tests of the frontend need only the built Verilator and a C++ compiler:

.. code-block:: bash

   test_regress/driver.py --vlt -j 0 test_regress/t/t_vhdl_*.py

Source
======

The frontend is in ``src/V3Vhdl*``; `docs/vhdl/architecture.rst
<docs/vhdl/architecture.rst>`_ describes it. It adds nothing to the AST or the runtime
library of Verilator. Outside it there are three new files for Verilog,
``src/V3LintRace.cpp`` (warnings), ``src/V3FirstChange.cpp`` and ``src/V3SchedStart.cpp``
(blocks and resets at the start), and changes of 432 lines in 35 files of Verilator, so
that new versions of Verilator are easy to merge.

The branch ``attila`` holds this fork. Other branches of this repository are for the
official project and have nothing to do with it. The README of the official project is in
`README.upstream.rst <README.upstream.rst>`_, and ``rfc_native_vhdl_frontend.rst`` is the
proposal that the author of hun/verilator wrote for the maintainers of Verilator; it
describes that fork.

Report problems with VHDL here, not to the official project. A problem that the official
Verilator shows with the same Verilog belongs `there
<https://github.com/verilator/verilator/issues>`_.

License
=======

Verilator is copyright Wilson Snyder and contributors, and is licensed under
LGPL-3.0-only OR Artistic-2.0. The additions in this fork have the same license.
