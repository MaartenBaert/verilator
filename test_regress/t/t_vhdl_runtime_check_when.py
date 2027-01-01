#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL indexes and resize that are checked at run time
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

# With threads, modules that report at the same time do so in another order
# With threads, modules that report at the same time do so in another order
test.scenarios('vlt')
test.top_filename = 't/t_vhdl_runtime_check_when.vhdl'

test.compile(verilator_flags2=[
    '--language', 'vhdl', '--binary', '--runtime-checks', '--debug-check', '-Wno-SELRANGE',
    '-Wno-VHDLSENS', '-Wno-VHDLAUDIT'
])

test.execute(all_run_flags=['+verilator+quiet'], expect_filename=test.golden_filename)

test.passes()
