#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL left operand that reports, of a condition that the right one decides
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_cond_left_runs.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--binary'])

test.execute(expect_filename=test.golden_filename)

test.passes()
