#!/usr/bin/env python3
# DESCRIPTION: Verilator: notes on index ranges that a netlist has otherwise
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_range_note.vhdl'

test.lint(verilator_flags2=['--language', 'vhdl', '--top-module', 't', '-Wwarn-VHDLAUDIT'],
          fails=True,
          expect_filename=test.golden_filename)

test.passes()
