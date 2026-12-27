#!/usr/bin/env python3
# DESCRIPTION: Verilator: bounded symbol tables in DFG synthesis
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.lint(verilator_flags2=['--stats', '--unroll-count', '4096', '--unroll-stmts', '100000'])

# Without the bound, this takes many GB
test.file_grep(test.stats,
               r'Optimizations, DFG, Synthesis, synt / non-synthesizable \(symbol table\)\s+(\d+)', 1)

test.passes()
